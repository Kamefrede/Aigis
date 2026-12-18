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
 * alone, so gxm_alpha_support works them out once per texture and a draw only adds a and b and maps the points. */
#ifndef P3_GXM_SUPPORT_H
#define P3_GXM_SUPPORT_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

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

/* The support's outline of a P8 or P4 texture (palette entries RGBA, as GXM reads them; texels rows of w or w / 2 bytes, a P4 byte's low
 * nibble first) into outline, counter-clockwise (in u right, v up), and the hull's area in the unit square into *area. Returns the outline's
 * vertex count, or 0 when no hull is worth clipping to: every texel's alpha 0 (left to the draw as it is), more than GXM_SUPPORT_MAX
 * outline vertices, or more than GXM_SUPPORT_MAX_AREA of the unit square. */
static inline int gxm_alpha_support(const uint8_t *palette, const uint8_t *texels, int depth, int w, int h, GxmSupportVertex *outline, float *area)
{
    const int rowBytes = depth == 8 ? w : w / 2;
    int *first = malloc((size_t)(h + h + 2 * (h + 1)) * sizeof *first), *last = first + h, *lo = last + h, *hi = lo + h + 1;
    float (*point)[2] = malloc((size_t)(h + 2) * 2 * sizeof *point);
    float (*chain)[2] = malloc((size_t)(h + 2) * 4 * sizeof *chain);
    int count = 0, points = 0;
    for (int y = 0; y < h; y++) {
        const uint8_t *row = texels + y * rowBytes;
#define GXM_SUPPORT_ALPHA(x) palette[(depth == 8 ? row[x] : (x) % 2 == 0 ? row[(x) / 2] & 15u : row[(x) / 2] >> 4) * 4 + 3]
        int x = 0;
        while (x < w && GXM_SUPPORT_ALPHA(x) == 0) x++;
        first[y] = x;
        x = w - 1;
        while (x >= first[y] && GXM_SUPPORT_ALPHA(x) == 0) x--;
        last[y] = first[y] == w ? -1 : x;
#undef GXM_SUPPORT_ALPHA
    }
    /* Sample cell (cx, cy): the samples with floor(s) = cx and floor(t) = cy, at u * w in [cx + 0.5, cx + 1.5]. A cell's rows are cy and
     * cy + 1, and past an edge both the wrapped row and the clamped one; its columns any of the rows' span with one more on the left, and
     * across the edge when the span touches it. Cell row cy spans columns lo[cy + 1] to hi[cy + 1] (hi -2: none). */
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
    free(first);
    return count;
}

/* The pixels of a draw's target where its texture can give a fragment alpha: the support outline with its rectangle grown so that it holds
 * every UV within `margin` pixels of the hull, plus how far the draw's attribute field strays from one affine map, mapped from UV to the
 * target, into out (count vertices, a convex polygon). screen and uv are the vertices' target pixels and texture coordinates as the GPU
 * interpolates them; corner holds each triangle's three vertex indices. Returns 0 when the draw cannot be clipped: a UV past the
 * support's range, a field with no inverse or straying more than a pixel from affine. */
static inline int gxm_support_polygon(const GxmSupportVertex *outline, int count, int texW, int texH, const float (*screen)[2], const float (*uv)[2],
                                      const uint16_t (*corner)[3], int triangles, float margin, float (*out)[2])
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
            stray = fmaxf(stray, fabsf(x0 + xu * q[0] + xv * q[1] - p[0]) + fabsf(y0 + yu * q[0] + yv * q[1] - p[1]));
        }
    if (stray > 1.0f) return 0;
    /* A disc of radius `grow` pixels spans m * |grad u| <= m * (|du/dx| + |du/dy|) in u, likewise in v; the UV gradients are the map's
     * inverse: du/dx = yv / J, du/dy = -xv / J, dv/dx = -yu / J, dv/dy = xu / J. */
    const float grow = margin + stray, jacobian = fabsf(xu * yv - xv * yu);
    const float a = grow * (fabsf(yv) + fabsf(xv)) / jacobian, b = grow * (fabsf(yu) + fabsf(xu)) / jacobian;
    for (int k = 0; k < count; k++) {
        const float u = outline[k].u + (float)outline[k].su * a, v = outline[k].v + (float)outline[k].sv * b;
        out[k][0] = x0 + xu * u + xv * v;
        out[k][1] = y0 + yu * u + yv * v;
    }
    return count;
}

#endif
