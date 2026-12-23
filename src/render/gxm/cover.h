/* Which pixels of its target a draw can reach (gxm.c's alpha reads and mesh culling), as pure functions so a host test reaches them
 * (tools/p3/tests/gxm_cover_test.c). */
#ifndef P3_GXM_COVER_H
#define P3_GXM_COVER_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

/* newlib's fminf and fmaxf, NaN rules included, inline: newlib's are calls that classify both operands (two more calls), and they were a
 * sixth of the boss's render-thread instructions (Vita3K block counts, bossfine-2819: 1.13 of 7.22 M a flip). */
static inline float gxm_minf(float x, float y) { return x != x ? y : y != y ? x : x < y ? x : y; }
static inline float gxm_maxf(float x, float y) { return x != x ? y : y != y ? x : x > y ? x : y; }

/* The same `count` words. newlib's memcmp is a call of some 150 instructions even where the first word differs. */
static inline int gxm_same_words(const void *a, const void *b, uint32_t count)
{
    const uint8_t *x = a, *y = b;
    for (uint32_t k = 0; k < count; k++) {
        uint32_t p, q;
        memcpy(&p, x + k * 4u, sizeof p);
        memcpy(&q, y + k * 4u, sizeof q);
        if (p != q) return 0;
    }
    return 1;
}

/* floorf and ceilf, bit for bit, inline: the Vita's VFPv3 has no rounding instruction, so newlib's are calls (0.24 M instructions a flip on
 * date94's Entrance menu, Vita3K block counts, date94-1050). A float of 2^23 or more is whole, as are the infinities; a NaN comes back as
 * it is. The result has the sign of x, so floorf(-0) and ceilf(-0.5) stay -0. */
static inline float gxm_floorf(float x)
{
    if (!(fabsf(x) < 8388608.0f)) return x;
    const float whole = (float)(int32_t)x;
    return copysignf(whole > x ? whole - 1.0f : whole, x);
}

static inline float gxm_ceilf(float x)
{
    if (!(fabsf(x) < 8388608.0f)) return x;
    const float whole = (float)(int32_t)x;
    return copysignf(whole < x ? whole + 1.0f : whole, x);
}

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

/* A box of a target whose every pixel holds alpha 1 but those of a box inside or across it, `stain` (each empty when x1 <= x0), after a draw
 * that writes alpha: `least`, the smallest alpha a fragment of it can have (under 0 unknown); `rect`, the box it fills whatever was there,
 * NULL for a draw that may leave a pixel out; and `reach`, a box that holds every fragment of a draw whose alpha can be under 1. */
static inline void gxm_full_after(uint16_t full[4], uint16_t stain[4], float least, const uint16_t *rect, const uint16_t *reach)
{
    if (!(least >= 1.0f)) {
        if (reach[2] <= reach[0] || reach[3] <= reach[1]) return;
        if (stain[2] <= stain[0]) {
            memcpy(stain, reach, 4 * sizeof *stain);
            return;
        }
        for (int k = 0; k < 2; k++) {
            if (reach[k] < stain[k]) stain[k] = reach[k];
            if (reach[k + 2] > stain[k + 2]) stain[k + 2] = reach[k + 2];
        }
        return;
    }
    if (rect == NULL) return;
    if (stain[0] >= rect[0] && stain[1] >= rect[1] && stain[2] <= rect[2] && stain[3] <= rect[3]) stain[2] = stain[0];
    const uint32_t held = full[2] > full[0] && full[3] > full[1] ? (uint32_t)(full[2] - full[0]) * (uint32_t)(full[3] - full[1]) : 0u;
    if ((uint32_t)(rect[2] - rect[0]) * (uint32_t)(rect[3] - rect[1]) >= held) memcpy(full, rect, 4 * sizeof *full);
}

/* The parts of box whose every pixel holds alpha 1 (gxm_full_after): up to four boxes that share no pixel, and in rest the box of the others,
 * empty when there is none. Returns how many. Under `least` pixels in all they are not worth their draw: none, and rest is box. */
static inline uint32_t gxm_full_parts(const uint16_t full[4], const uint16_t stain[4], const uint16_t box[4], uint32_t least, uint16_t part[4][4], uint16_t rest[4])
{
    memcpy(rest, box, 4 * sizeof *rest);
    if (!(full[2] > full[0] && full[3] > full[1] && box[0] >= full[0] && box[1] >= full[1] && box[2] <= full[2] && box[3] <= full[3])) return 0;
    for (int k = 0; k < 2; k++) {
        if (stain[k] > rest[k]) rest[k] = stain[k];
        if (stain[k + 2] < rest[k + 2]) rest[k + 2] = stain[k + 2];
    }
    if (stain[2] <= stain[0] || rest[2] <= rest[0] || rest[3] <= rest[1]) {
        memcpy(part[0], box, 4 * sizeof *box);
        rest[2] = rest[0];
        return 1;
    }
    const uint16_t around[4][4] = {{box[0], box[1], box[2], rest[1]}, {box[0], rest[3], box[2], box[3]}, {box[0], rest[1], rest[0], rest[3]}, {rest[2], rest[1], box[2], rest[3]}};
    uint32_t count = 0, pixels = 0;
    for (int k = 0; k < 4; k++) {
        if (around[k][2] <= around[k][0] || around[k][3] <= around[k][1]) continue;
        memcpy(part[count++], around[k], sizeof around[k]);
        pixels += (uint32_t)(around[k][2] - around[k][0]) * (uint32_t)(around[k][3] - around[k][1]);
    }
    if (pixels >= least) return count;
    memcpy(rest, box, 4 * sizeof *rest);
    return 0;
}

/* The pixel box (x0, y0, x1, y1, x1 and y1 past the last) a rectangle with sides along the axes fills on a w x h target: two triangles,
 * vertices p (clip x, y, z, w at w 1; three a triangle, in order), that share its diagonal vertex for vertex, so the rasteriser's fill rule
 * gives each pixel on it to exactly one of them. The box holds the pixels whose centres lie inside it by 1/64 of a pixel or more, cut to
 * the target. Returns 0 for any other shape, or when it holds no pixel. */
static inline int gxm_rect_pixels(const float *const p[6], float w, float h, uint16_t box[4])
{
    int shared = 0, diagonal[2] = {0, 0};
    for (int a = 0; a < 3; a++)
        for (int b = 0; b < 3; b++)
            if (gxm_same_words(p[a], p[3 + b], 4)) {
                if (shared < 2) diagonal[shared] = a;
                shared++;
            }
    if (shared != 2) return 0;
    float x[6], y[6];
    for (int k = 0; k < 6; k++) {
        if (p[k][3] != 1.0f) return 0;
        x[k] = (p[k][0] / p[k][3] + 1.0f) * 0.5f * w;
        y[k] = (1.0f - p[k][1] / p[k][3]) * 0.5f * h;
    }
    for (int t = 0; t < 6; t += 3)
        for (int a = t; a < t + 3; a++)
            if (x[a] == x[t + (a - t + 1) % 3] && y[a] == y[t + (a - t + 1) % 3]) return 0;
    const float x0 = gxm_minf(x[0], gxm_minf(x[1], x[2])), x1 = gxm_maxf(x[0], gxm_maxf(x[1], x[2]));
    const float y0 = gxm_minf(y[0], gxm_minf(y[1], y[2])), y1 = gxm_maxf(y[0], gxm_maxf(y[1], y[2]));
    for (int k = 0; k < 6; k++)
        if ((x[k] != x0 && x[k] != x1) || (y[k] != y0 && y[k] != y1)) return 0;
    const int a = diagonal[0], b = diagonal[1];
    if (x0 == x1 || y0 == y1 || x[a] == x[b] || y[a] == y[b]) return 0;
    const float margin = 1.0f / 64.0f;
    const float at[4] = {gxm_ceilf(x0 - 0.5f + margin), gxm_ceilf(y0 - 0.5f + margin), gxm_floorf(x1 - 0.5f - margin) + 1.0f, gxm_floorf(y1 - 0.5f - margin) + 1.0f};
    const float size[4] = {w, h, w, h};
    for (int k = 0; k < 4; k++) box[k] = (uint16_t)gxm_minf(gxm_maxf(at[k], 0.0f), size[k]);
    return box[2] > box[0] && box[3] > box[1];
}

/* 1 when two screen triangles that share an edge, their other corners on either side of it, hold every pixel of the box (x0, y0, x1, y1, ends
 * exclusive), whatever way their quad is turned: the box lies a pixel or more inside each of the quad's four edges, and what is inside all
 * four is inside the quad, bent inward or not. The GPU gives each pixel centre on the shared edge to one of the two. */
static inline int gxm_quad_holds(const float *const p[6], float w, float h, const uint16_t box[4])
{
    float at[6][2];
    for (int k = 0; k < 6; k++) {
        if (!(p[k][3] > 0.0f)) return 0;
        at[k][0] = (p[k][0] / p[k][3] + 1.0f) * 0.5f * w;
        at[k][1] = (1.0f - p[k][1] / p[k][3]) * 0.5f * h;
    }
    int alone[2] = {-1, -1}, shared = 0;
    for (int t = 0; t < 2; t++) {
        for (int k = 0; k < 3; k++) {
            int met = 0;
            for (int j = 0; j < 3; j++) met |= memcmp(p[t * 3 + k], p[(1 - t) * 3 + j], 4 * sizeof(float)) == 0;
            if (met) shared++;
            else alone[t] = t * 3 + k;
        }
    }
    if (shared != 4 || alone[0] < 0 || alone[1] < 0) return 0;
    const int first = alone[0], next = (first + 1) % 3, last = (first + 2) % 3;
    const float *quad[4] = {at[first], at[next], at[alone[1]], at[last]};
    const float turn = (quad[1][0] - quad[0][0]) * (quad[3][1] - quad[0][1]) - (quad[3][0] - quad[0][0]) * (quad[1][1] - quad[0][1]);
    const float side = turn > 0.0f ? 1.0f : -1.0f;
    for (int e = 0; e < 4; e++) {
        const float *a = quad[e], *b = quad[(e + 1) & 3];
        const float dx = b[0] - a[0], dy = b[1] - a[1], margin = fabsf(dx) + fabsf(dy);
        for (int c = 0; c < 4; c++) {
            const float x = (float)box[(c & 1) * 2], y = (float)box[(c >> 1) * 2 + 1];
            if (!(side * (dx * (y - a[1]) - dy * (x - a[0])) >= margin)) return 0;
        }
    }
    return 1;
}

/* 1 when a triangle draw reaches no pixel: its count vertices, clip x, y, z, w at the start of every stride bytes, all lie at or beyond one
 * same side of the view. x + w and its like are linear, so every point between them does too, whatever the sign of w. */
static inline int gxm_clip_outside(const void *vertices, size_t stride, uint32_t count)
{
    unsigned outside = 15u; /* bit 2a: axis a at or past +w; bit 2a + 1: at or past -w */
    for (uint32_t k = 0; k < count && outside != 0u; k++) {
        const float *p = (const float *)(const void *)((const char *)vertices + k * stride);
        for (int a = 0; a < 2; a++) {
            if (!(p[a] >= p[3])) outside &= ~(1u << (2 * a));
            if (!(p[a] <= -p[3])) outside &= ~(2u << (2 * a));
        }
    }
    return outside != 0u;
}

/* 1 when a pixel box (gxm_rect_pixels) holds every pixel of a w x h target whose centre lies in a polygon: its count vertices, clip x, y, z, w
 * with w 1 at the start of every stride bytes. */
static inline int gxm_box_holds(const uint16_t box[4], const void *vertices, size_t stride, uint32_t count, float w, float h)
{
    float x0 = w, y0 = h, x1 = 0.0f, y1 = 0.0f;
    for (uint32_t k = 0; k < count; k++) {
        const float *p = (const float *)(const void *)((const char *)vertices + k * stride);
        const float x = gxm_minf(gxm_maxf((p[0] + 1.0f) * 0.5f * w, 0.0f), w), y = gxm_minf(gxm_maxf((1.0f - p[1]) * 0.5f * h, 0.0f), h);
        x0 = gxm_minf(x0, x), x1 = gxm_maxf(x1, x), y0 = gxm_minf(y0, y), y1 = gxm_maxf(y1, y);
    }
    return x0 >= (float)box[0] && y0 >= (float)box[1] && x1 <= (float)box[2] && y1 <= (float)box[3];
}

/* The most boxes a GxmBoxes set holds, and the most cells gxm_boxes_add checks: past them, a set holds nothing. */
#define GXM_BOXES 64
#define GXM_BOXES_CELLS 1024

/* Pixel boxes, as gxm_rect_pixels makes them, that may together hold every pixel of a box `of` (gxm_boxes_add). The set starts again at
 * the box after count goes to 0. */
typedef struct {
    uint16_t box[GXM_BOXES][4];
    uint8_t count;
    uint8_t state;     /* GXM_BOXES_*: what the set's last full check found */
    uint16_t missed[2]; /* GXM_BOXES_MISSED: a pixel of `of` that no box holds */
    uint32_t inside;   /* the boxes' areas inside `of`, summed */
} GxmBoxes;

enum { GXM_BOXES_UNCHECKED, GXM_BOXES_MISSED, GXM_BOXES_TOO_MANY_CELLS };

/* What gxm_boxes_add's full check finds of count boxes and `of`: it splits `of` at every box edge inside it and asks each cell for a box
 * holding it. Returns 1 when each has one; otherwise 0 and the state, with a pixel of a cell no box holds in missed. */
static inline int gxm_boxes_check(const uint16_t (*box)[4], unsigned count, const uint16_t of[4], uint8_t *state, uint16_t missed[2])
{
    uint16_t edge[2][2 + 2 * GXM_BOXES];
    unsigned edges[2] = {0, 0};
    for (int axis = 0; axis < 2; axis++) {
        uint16_t *e = edge[axis];
        e[edges[axis]++] = of[axis];
        e[edges[axis]++] = of[axis + 2];
        for (unsigned i = 0; i < count; i++)
            for (int side = 0; side < 4; side += 2)
                if (box[i][axis + side] > of[axis] && box[i][axis + side] < of[axis + 2]) e[edges[axis]++] = box[i][axis + side];
        unsigned kept = 0;
        for (unsigned i = 0; i < edges[axis]; i++) {
            unsigned at = kept;
            while (at > 0 && e[at - 1] > e[i]) at--;
            if (at > 0 && e[at - 1] == e[i]) continue;
            const uint16_t value = e[i];
            memmove(e + at + 1, e + at, (kept - at) * sizeof *e);
            e[at] = value;
            kept++;
        }
        edges[axis] = kept;
    }
    if ((edges[0] - 1u) * (edges[1] - 1u) > GXM_BOXES_CELLS) {
        *state = GXM_BOXES_TOO_MANY_CELLS;
        return 0;
    }
    for (unsigned i = 0; i + 1 < edges[0]; i++)
        for (unsigned j = 0; j + 1 < edges[1]; j++) {
            unsigned k = 0;
            while (k < count && !(box[k][0] <= edge[0][i] && edge[0][i + 1] <= box[k][2] && box[k][1] <= edge[1][j] && edge[1][j + 1] <= box[k][3])) k++;
            if (k < count) continue;
            *state = GXM_BOXES_MISSED;
            missed[0] = edge[0][i];
            missed[1] = edge[1][j];
            return 0;
        }
    return 1;
}

/* Adds box to set s (count below GXM_BOXES, `of` the same since count was 0) and returns 1 when the boxes then hold every pixel of `of`:
 * their areas inside it add up to its own, and the full check (gxm_boxes_check) finds a box for each cell, the cells being at most
 * GXM_BOXES_CELLS. A box only adds edges and pixels, so the full check runs again only when the new box holds the pixel it last missed:
 * too many cells stay too many, and a missed pixel the new box leaves out is still missed. The full check before, run at every box,
 * sorted every box edge each time: boss-1000's 49 boxes over the whole target took 0.5 M instructions a flip (Vita3K block counts). */
static inline int gxm_boxes_add(GxmBoxes *s, const uint16_t box[4], const uint16_t of[4])
{
    if (s->count == 0) {
        s->state = GXM_BOXES_UNCHECKED;
        s->inside = 0;
    }
    memcpy(s->box[s->count++], box, sizeof s->box[0]);
    if (of[2] <= of[0] || of[3] <= of[1] || s->state == GXM_BOXES_TOO_MANY_CELLS) return 0;
    const int w = (box[2] < of[2] ? box[2] : of[2]) - (box[0] > of[0] ? box[0] : of[0]);
    const int h = (box[3] < of[3] ? box[3] : of[3]) - (box[1] > of[1] ? box[1] : of[1]);
    if (w > 0 && h > 0) s->inside += (uint32_t)w * (uint32_t)h;
    const int holdsMissed = box[0] <= s->missed[0] && s->missed[0] < box[2] && box[1] <= s->missed[1] && s->missed[1] < box[3];
    if (s->state == GXM_BOXES_MISSED && holdsMissed) s->state = GXM_BOXES_UNCHECKED;
    if (s->inside < (uint32_t)(of[2] - of[0]) * (uint32_t)(of[3] - of[1]) || s->state != GXM_BOXES_UNCHECKED) return 0;
    return gxm_boxes_check((const uint16_t (*)[4])s->box, s->count, of, &s->state, s->missed);
}

/* The boxes a draw is drawn over, one draw through a region clip each (gxm_reads_add): whole tiles, as the clip takes them. Two become the
 * box holding both when that adds at most GXM_READS_GAP pixels: a draw costs what shading some thousand pixels does, and render-thread time. */
#define GXM_READS 8
#define GXM_READS_TILE 32
#define GXM_READS_GAP 4096
typedef struct {
    uint16_t box[GXM_READS][4];
    uint8_t count;
} GxmReads;

/* Adds a pixel box (x0, y0, x1, y1, ends exclusive; an empty one adds nothing) to the set, whose boxes then hold every pixel added. A box
 * may pass the target's end by less than a tile. A full set joins the two that grow least. */
static inline void gxm_reads_add(GxmReads *r, const uint16_t box[4])
{
    if (box[2] <= box[0] || box[3] <= box[1]) return;
    int at[4];
    for (int k = 0; k < 2; k++) {
        at[k] = box[k] & ~(GXM_READS_TILE - 1);
        at[k + 2] = (box[k + 2] + GXM_READS_TILE - 1) & ~(GXM_READS_TILE - 1);
    }
    while (r->count > 0) {
        unsigned nearest = 0;
        int least = 0, joined[4] = {0};
        for (unsigned i = 0; i < r->count; i++) {
            const uint16_t *b = r->box[i];
            const int both[4] = {at[0] < b[0] ? at[0] : b[0], at[1] < b[1] ? at[1] : b[1], at[2] > b[2] ? at[2] : b[2], at[3] > b[3] ? at[3] : b[3]};
            const int grown = (both[2] - both[0]) * (both[3] - both[1]) - (at[2] - at[0]) * (at[3] - at[1]) - (b[2] - b[0]) * (b[3] - b[1]);
            if (i > 0 && grown >= least) continue;
            nearest = i;
            least = grown;
            memcpy(joined, both, sizeof joined);
        }
        if (least > GXM_READS_GAP && r->count < GXM_READS) break;
        memcpy(at, joined, sizeof at);
        memcpy(r->box[nearest], r->box[--r->count], sizeof r->box[0]);
    }
    for (int k = 0; k < 4; k++) r->box[r->count][k] = (uint16_t)at[k];
    r->count++;
}

/* Four floats at once. Off the Vita (the host tests) as GCC's vectors, with the same steps. */
#ifdef __ARM_NEON
typedef float32x4_t GxmLanes;
static inline GxmLanes gxm_lanes(const float *p) { return vld1q_f32(p); }
static inline GxmLanes gxm_lanes_all(float x) { return vdupq_n_f32(x); }
static inline void gxm_lanes_store(float *p, GxmLanes a) { vst1q_f32(p, a); }
static inline GxmLanes gxm_lanes_add(GxmLanes a, GxmLanes b) { return vaddq_f32(a, b); }
static inline GxmLanes gxm_lanes_sub(GxmLanes a, GxmLanes b) { return vsubq_f32(a, b); }
static inline GxmLanes gxm_lanes_mul(GxmLanes a, GxmLanes b) { return vmulq_f32(a, b); }
static inline GxmLanes gxm_lanes_mla(GxmLanes a, GxmLanes b, GxmLanes c) { return vmlaq_f32(a, b, c); }
static inline GxmLanes gxm_lanes_min(GxmLanes a, GxmLanes b) { return vminq_f32(a, b); }
static inline GxmLanes gxm_lanes_max(GxmLanes a, GxmLanes b) { return vmaxq_f32(a, b); }
static inline GxmLanes gxm_lanes_abs(GxmLanes a) { return vabsq_f32(a); }
#define GXM_LANES_AT(a, k) ((k) < 2 ? vdupq_lane_f32(vget_low_f32(a), (k) & 1) : vdupq_lane_f32(vget_high_f32(a), (k) & 1))
/* The square root of a (0 or more), by the CPU's estimate of 1 / sqrt(a) and two of its steps: within 1e-6 of it. */
static inline GxmLanes gxm_lanes_root(GxmLanes a)
{
    const float32x4_t some = vmaxq_f32(a, vdupq_n_f32(1e-30f));
    float32x4_t r = vrsqrteq_f32(some);
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(some, r), r));
    r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(some, r), r));
    return vmulq_f32(some, r);
}
/* 1 / a (a above 0), by the CPU's estimate and two of its steps: within 1e-6 of it. */
static inline GxmLanes gxm_lanes_inverse(GxmLanes a)
{
    float32x4_t r = vrecpeq_f32(a);
    r = vmulq_f32(r, vrecpsq_f32(a, r));
    return vmulq_f32(r, vrecpsq_f32(a, r));
}
/* By the bits of b - a as an integer, below 0 for a negative float alone (a NaN of NEON's is positive): GCC makes a float compare of vectors four of the VFP's. */
static inline int gxm_lanes_any_above(GxmLanes a, GxmLanes b)
{
    const uint32x4_t above = vcgtq_s32(vdupq_n_s32(0), vreinterpretq_s32_f32(vsubq_f32(b, a)));
    const uint32x2_t any = vorr_u32(vget_low_u32(above), vget_high_u32(above));
    return vget_lane_u64(vreinterpret_u64_u32(any), 0) != 0;
}
static inline void gxm_lanes_turn(GxmLanes row[4])
{
    const float32x4x2_t even = vzipq_f32(row[0], row[2]), odd = vzipq_f32(row[1], row[3]);
    const float32x4x2_t low = vzipq_f32(even.val[0], odd.val[0]), high = vzipq_f32(even.val[1], odd.val[1]);
    row[0] = low.val[0], row[1] = low.val[1], row[2] = high.val[0], row[3] = high.val[1];
}
#else
typedef float GxmLanes __attribute__((vector_size(16)));
static inline GxmLanes gxm_lanes(const float *p) { return (GxmLanes){p[0], p[1], p[2], p[3]}; }
static inline GxmLanes gxm_lanes_all(float x) { return (GxmLanes){x, x, x, x}; }
static inline void gxm_lanes_store(float *p, GxmLanes a) { memcpy(p, &a, sizeof a); }
static inline GxmLanes gxm_lanes_add(GxmLanes a, GxmLanes b) { return a + b; }
static inline GxmLanes gxm_lanes_sub(GxmLanes a, GxmLanes b) { return a - b; }
static inline GxmLanes gxm_lanes_mul(GxmLanes a, GxmLanes b) { return a * b; }
static inline GxmLanes gxm_lanes_mla(GxmLanes a, GxmLanes b, GxmLanes c) { return a + b * c; }
static inline GxmLanes gxm_lanes_min(GxmLanes a, GxmLanes b) { return (GxmLanes){gxm_minf(a[0], b[0]), gxm_minf(a[1], b[1]), gxm_minf(a[2], b[2]), gxm_minf(a[3], b[3])}; }
static inline GxmLanes gxm_lanes_max(GxmLanes a, GxmLanes b) { return (GxmLanes){gxm_maxf(a[0], b[0]), gxm_maxf(a[1], b[1]), gxm_maxf(a[2], b[2]), gxm_maxf(a[3], b[3])}; }
static inline GxmLanes gxm_lanes_abs(GxmLanes a) { return (GxmLanes){fabsf(a[0]), fabsf(a[1]), fabsf(a[2]), fabsf(a[3])}; }
#define GXM_LANES_AT(a, k) gxm_lanes_all((a)[k])
static inline GxmLanes gxm_lanes_root(GxmLanes a) { return (GxmLanes){sqrtf(a[0]), sqrtf(a[1]), sqrtf(a[2]), sqrtf(a[3])}; }
static inline GxmLanes gxm_lanes_inverse(GxmLanes a) { return gxm_lanes_all(1.0f) / a; }
static inline int gxm_lanes_any_above(GxmLanes a, GxmLanes b) { return a[0] > b[0] || a[1] > b[1] || a[2] > b[2] || a[3] > b[3]; }
static inline void gxm_lanes_turn(GxmLanes row[4])
{
    const GxmLanes a = row[0], b = row[1], c = row[2], d = row[3];
    for (int k = 0; k < 4; k++) row[k] = (GxmLanes){a[k], b[k], c[k], d[k]};
}
#endif

/* Whether two cameras (4 x 4 rows) are the same bits. */
static inline int gxm_same_clip(const float a[16], const float b[16])
{
    uint32_t differ = 0;
    for (int k = 0; k < 16; k++) {
        uint32_t x, y;
        memcpy(&x, a + k, sizeof x);
        memcpy(&y, b + k, sizeof y);
        differ |= x ^ y;
    }
    return differ == 0;
}

/* Four rows over the world (x, y, z, 1) placed by the 3 x 4 rows at m: their terms in x, y, z and 1 of what m places. by[k] holds term k of the four. */
static inline void gxm_rows_through(const GxmLanes by[4], const float *m, GxmLanes through[4])
{
    const GxmLanes m0 = gxm_lanes(m), m1 = gxm_lanes(m + 4), m2 = gxm_lanes(m + 8);
#define GXM_THROUGH(k) gxm_lanes_mla(gxm_lanes_mla(gxm_lanes_mul(by[0], GXM_LANES_AT(m0, k)), by[1], GXM_LANES_AT(m1, k)), by[2], GXM_LANES_AT(m2, k))
    through[0] = GXM_THROUGH(0);
    through[1] = GXM_THROUGH(1);
    through[2] = GXM_THROUGH(2);
    through[3] = GXM_THROUGH(3);
#undef GXM_THROUGH
}

/* The magnitudes of the terms of the four rows `by` over the world placed by m, for points no further from 0 than reach (x, y, z, 1). */
static inline GxmLanes gxm_rows_terms(const GxmLanes by[4], const float *m, GxmLanes reach)
{
    GxmLanes size[4] = {gxm_lanes_mul(gxm_lanes_abs(gxm_lanes(m)), reach), gxm_lanes_mul(gxm_lanes_abs(gxm_lanes(m + 4)), reach), gxm_lanes_mul(gxm_lanes_abs(gxm_lanes(m + 8)), reach), gxm_lanes_all(0.0f)};
    gxm_lanes_turn(size);
    const GxmLanes sum = gxm_lanes_add(gxm_lanes_add(size[0], size[1]), gxm_lanes_add(size[2], size[3])); /* of world x, y and z */
    const GxmLanes xy = gxm_lanes_mla(gxm_lanes_mul(gxm_lanes_abs(by[0]), GXM_LANES_AT(sum, 0)), gxm_lanes_abs(by[1]), GXM_LANES_AT(sum, 1));
    return gxm_lanes_mla(xy, gxm_lanes_abs(by[2]), GXM_LANES_AT(sum, 2));
}

/* The four sides of the view as gxm_rows_through's rows, a point outside where its row is above 0: clip x past +w, past -w, y past +w, past -w. */
static inline void gxm_view_sides(const float clip[16], GxmLanes by[4])
{
    const GxmLanes x = gxm_lanes(clip), y = gxm_lanes(clip + 4), w = gxm_lanes(clip + 12), none = gxm_lanes_all(0.0f);
    by[0] = gxm_lanes_sub(x, w), by[1] = gxm_lanes_sub(gxm_lanes_sub(none, x), w), by[2] = gxm_lanes_sub(y, w), by[3] = gxm_lanes_sub(gxm_lanes_sub(none, y), w);
    gxm_lanes_turn(by);
}

/* Clip x, y and w (and w again) as gxm_rows_through's rows. */
static inline void gxm_view_axes(const float clip[16], GxmLanes by[4])
{
    by[0] = gxm_lanes(clip), by[1] = gxm_lanes(clip + 4), by[2] = by[3] = gxm_lanes(clip + 12);
    gxm_lanes_turn(by);
}

/* The least and the most of clip x, y and w over the box [lo, hi], placed and seen as in gxm_box_outside. */
static inline void gxm_box_ends(const float lo[3], const float hi[3], const float rows[12], const float clip[16], float least[4], float most[4])
{
    GxmLanes by[4], through[4];
    gxm_view_axes(clip, by);
    gxm_rows_through(by, rows, through);
    GxmLanes low = gxm_lanes_add(through[3], by[3]), high = low;
    for (int k = 0; k < 3; k++) {
        const GxmLanes a = gxm_lanes_mul(through[k], gxm_lanes_all(lo[k])), b = gxm_lanes_mul(through[k], gxm_lanes_all(hi[k]));
        low = gxm_lanes_add(low, gxm_lanes_min(a, b));
        high = gxm_lanes_add(high, gxm_lanes_max(a, b));
    }
    gxm_lanes_store(least, low);
    gxm_lanes_store(most, high);
}

/* 1 when every point of the box [lo, hi] in geometry space lands beyond one side plane of the view (clip x or y past w or -w), placed by
 * rows (3 x 4, geometry to world, as gxm.c's bone palette) and seen through clip (4 x 4 rows, world to clip): a triangle within it has no
 * pixel, whatever the GPU clips it against, since clipping keeps a point within the convex hull of its triangle's vertices. Each corner must
 * clear the plane by more than the rounding of the two transforms here and in the vertex program: 1e-5 of the sum of the magnitudes of
 * their terms, some 40 float32 rounding steps of each. */
static inline int gxm_box_outside(const float lo[3], const float hi[3], const float rows[12], const float clip[16])
{
    GxmLanes by[4], through[4];
    gxm_view_sides(clip, by);
    gxm_rows_through(by, rows, through);
    GxmLanes least = gxm_lanes_add(through[3], by[3]);
    float reach[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    for (int k = 0; k < 3; k++) {
        least = gxm_lanes_add(least, gxm_lanes_min(gxm_lanes_mul(through[k], gxm_lanes_all(lo[k])), gxm_lanes_mul(through[k], gxm_lanes_all(hi[k]))));
        const float low = fabsf(lo[k]), high = fabsf(hi[k]);
        reach[k] = low > high ? low : high;
    }
    const GxmLanes magnitude = gxm_lanes_add(gxm_rows_terms(by, rows, gxm_lanes(reach)), gxm_lanes_abs(by[3]));
    return gxm_lanes_any_above(least, gxm_lanes_mul(magnitude, gxm_lanes_all(1e-5f)));
}

/* A corner of a box in clip space, x, y, z, w, and what each may be off by. */
typedef struct {
    float at[4], off[4];
} GxmSeenCorner;

/* Widens seen by a corner; 0 when it may be at or behind the eye. */
static inline int gxm_corner_seen(const GxmSeenCorner *c, float seen[4])
{
    const float nearest = c->at[3] - c->off[3], farthest = c->at[3] + c->off[3];
    if (!(nearest > 1e-6f)) return 0;
    for (int a = 0; a < 2; a++) {
        const float least = c->at[a] - c->off[a], most = c->at[a] + c->off[a];
        seen[a] = gxm_minf(seen[a], gxm_minf(least / nearest, least / farthest));
        seen[a + 2] = gxm_maxf(seen[a + 2], gxm_maxf(most / nearest, most / farthest));
    }
    return 1;
}

/* Bounds on x / w and y / w (seen: least x, least y, most x, most y) of every point of the box [lo, hi] past the near plane (z >= -w, as the
 * GPU clips), placed and seen as in gxm_box_outside and with its allowance for the rounding: with every w above 0 the view keeps lines lines,
 * so those points stay within the corners past the plane and the points where the box's edges cross it. seen is empty (least above most)
 * when no point is past it. 0 when a corner may be at or behind the eye. */
static inline int gxm_box_seen(const float lo[3], const float hi[3], const float rows[12], const float clip[16], float seen[4])
{
    GxmSeenCorner corner[8];
    float past[8];
    seen[0] = seen[1] = INFINITY;
    seen[2] = seen[3] = -INFINITY;
    for (unsigned c = 0; c < 8u; c++) {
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
        for (int a = 0; a < 4; a++) {
            const float *row = clip + a * 4;
            float at = row[3], magnitude = fabsf(row[3]);
            for (int k = 0; k < 3; k++) {
                at += row[k] * world[k];
                magnitude += fabsf(row[k]) * size[k];
            }
            corner[c].at[a] = at;
            corner[c].off[a] = 1e-5f * magnitude;
        }
        past[c] = corner[c].at[2] + corner[c].at[3] + 2.0f * (corner[c].off[2] + corner[c].off[3]);
    }
    for (unsigned c = 0; c < 8u; c++) {
        if (past[c] >= 0.0f) {
            if (!gxm_corner_seen(&corner[c], seen)) return 0;
            continue;
        }
        for (unsigned side = 1; side < 8u; side <<= 1) {
            const GxmSeenCorner *from = &corner[c], *to = &corner[c ^ side];
            if (!(past[c ^ side] >= 0.0f)) continue;
            const float along = past[c] / (past[c] - past[c ^ side]);
            GxmSeenCorner cut;
            for (int a = 0; a < 4; a++) {
                cut.at[a] = from->at[a] + along * (to->at[a] - from->at[a]);
                cut.off[a] = gxm_maxf(from->off[a], to->off[a]);
            }
            if (!gxm_corner_seen(&cut, seen)) return 0;
        }
    }
    return !isnan(seen[0] + seen[1]) && (seen[0] > seen[2] || isfinite(seen[0] + seen[1] + seen[2] + seen[3]));
}

/* The largest clip w of any point of the box [lo, hi], placed and seen as in gxm_box_outside and with its allowance for the rounding: a bound
 * from above on the w the vertex program gives a vertex in it. */
static inline float gxm_box_farthest(const float lo[3], const float hi[3], const float rows[12], const float clip[16])
{
    const float *w = clip + 12;
    float most = w[3], magnitude = fabsf(w[3]);
    for (int r = 0; r < 3; r++) {
        most += w[r] * rows[r * 4 + 3];
        magnitude += fabsf(w[r] * rows[r * 4 + 3]);
    }
    for (int k = 0; k < 3; k++) {
        const float through = w[0] * rows[k] + w[1] * rows[4 + k] + w[2] * rows[8 + k];
        const float terms = fabsf(w[0] * rows[k]) + fabsf(w[1] * rows[4 + k]) + fabsf(w[2] * rows[8 + k]);
        most += gxm_maxf(through * lo[k], through * hi[k]);
        magnitude += terms * gxm_maxf(fabsf(lo[k]), fabsf(hi[k]));
    }
    return most + 1e-5f * magnitude;
}

/* 1 when the vertex programs' fog factor, saturate((end - w) / max(end - start, 1e-3)), is 1 at every clip w up to farthest. */
static inline int gxm_before_fog(float farthest, float start, float end) { return end - start > 1e-3f && farthest <= start; }

/* Where a skinned bucket's vertices can go: per bone that moves one of them (weight other than 0), the sphere around their geometry-space
 * positions; the range of their weight sums (weightMin -1: a negative weight, which no sphere bounds); and the weight slots they use, at
 * least 1: every slot past them holds weight 0 in every vertex. */
typedef struct {
    float centre[3], radius;
    uint32_t bone;
} GxmBoneSphere;
typedef struct {
    GxmBoneSphere *sphere;
    float (*box)[6]; /* what sphere i is around (lo, hi), in the block sphere heads */
    uint32_t count;
    float weightMin, weightMax;
    uint32_t weights;
} GxmBucketBones;

/* A position as a vector, and the smallest or largest of two by coordinate. The fourth lane is whatever follows the position in memory and
 * means nothing; a geometry's positions are never its last array, so that load stays inside it. */
#ifdef __ARM_NEON
typedef float32x4_t GxmPoint;
static inline GxmPoint gxm_point(const float *p) { return vld1q_f32(p); }
static inline GxmPoint gxm_point_all(float x) { return vdupq_n_f32(x); }
static inline GxmPoint gxm_point_min(GxmPoint a, GxmPoint b) { return vminq_f32(a, b); }
static inline GxmPoint gxm_point_max(GxmPoint a, GxmPoint b) { return vmaxq_f32(a, b); }
static inline float gxm_point_x(GxmPoint p) { return vgetq_lane_f32(p, 0); }
static inline void gxm_point_store(float out[3], GxmPoint p)
{
    vst1_f32(out, vget_low_f32(p));
    vst1q_lane_f32(out + 2, p, 2);
}
#else
typedef struct { float at[3]; } GxmPoint;
static inline GxmPoint gxm_point(const float *p) { return (GxmPoint){{p[0], p[1], p[2]}}; }
static inline GxmPoint gxm_point_all(float x) { return (GxmPoint){{x, x, x}}; }
static inline GxmPoint gxm_point_min(GxmPoint a, GxmPoint b)
{
    return (GxmPoint){{gxm_minf(a.at[0], b.at[0]), gxm_minf(a.at[1], b.at[1]), gxm_minf(a.at[2], b.at[2])}};
}
static inline GxmPoint gxm_point_max(GxmPoint a, GxmPoint b)
{
    return (GxmPoint){{gxm_maxf(a.at[0], b.at[0]), gxm_maxf(a.at[1], b.at[1]), gxm_maxf(a.at[2], b.at[2])}};
}
static inline float gxm_point_x(GxmPoint p) { return p.at[0]; }
static inline void gxm_point_store(float out[3], GxmPoint p) { memcpy(out, p.at, sizeof p.at); }
#endif

/* The box (lo, hi) of count positions; lo past hi for none. */
static inline void gxm_position_box(const float *positions, uint32_t count, float box[6])
{
    GxmPoint lo = gxm_point_all(INFINITY), hi = gxm_point_all(-INFINITY);
    for (uint32_t i = 0; i < count; i++) {
        const GxmPoint p = gxm_point(positions + i * 3u);
        lo = gxm_point_min(lo, p);
        hi = gxm_point_max(hi, p);
    }
    gxm_point_store(box, lo);
    gxm_point_store(box + 3, hi);
}

/* Fills b's spheres from the box of each of `rows` bones, lo past hi for a bone that moves nothing. The radius is the half diagonal of the
 * box, plus the rounding of its centre and root. */
static inline void gxm_bone_spheres(GxmBucketBones *b, GxmPoint (*box)[2], uint32_t rows)
{
    uint32_t moving = 0;
    for (uint32_t i = 0; i < rows; i++) moving += gxm_point_x(box[i][0]) <= gxm_point_x(box[i][1]);
    b->sphere = malloc(moving * (sizeof *b->sphere + sizeof *b->box));
    b->box = (float (*)[6])(b->sphere + moving);
    for (uint32_t i = 0; i < rows; i++) {
        if (!(gxm_point_x(box[i][0]) <= gxm_point_x(box[i][1]))) continue;
        float *lo = b->box[b->count], *hi = lo + 3;
        gxm_point_store(lo, box[i][0]);
        gxm_point_store(hi, box[i][1]);
        GxmBoneSphere *s = &b->sphere[b->count++];
        float r2 = 0.0f, size = 0.0f;
        for (int c = 0; c < 3; c++) {
            s->centre[c] = 0.5f * (lo[c] + hi[c]);
            const float half = 0.5f * (hi[c] - lo[c]);
            r2 += half * half;
            size += fabsf(s->centre[c]) + half;
        }
        s->radius = sqrtf(r2) + 1e-5f * size;
        s->bone = i;
    }
}

/* The bounds of the vertices first to first + count, with four bone indices and weights per vertex; a bone index of `bones` or past it has
 * weight 0, as gxm.c mesh_vertices builds the vertices. */
static inline GxmBucketBones gxm_bucket_bones(const float *positions, const uint8_t *boneIndices, const float *boneWeights, uint32_t bones,
                                              uint32_t first, uint32_t count)
{
    GxmBucketBones b = {NULL, NULL, 0, INFINITY, -INFINITY, 1};
    GxmPoint (*box)[2] = malloc(bones * sizeof *box);
    for (uint32_t i = 0; i < bones; i++) box[i][0] = gxm_point_all(INFINITY), box[i][1] = gxm_point_all(-INFINITY);
    uint32_t slots = 1; /* bit k: a vertex uses weight slot k */
    int negative = 0;
    /* Nearly every vertex moves with one bone, and the ones beside it with the same: their box stays in registers until the bone changes. */
    GxmPoint lo = gxm_point_all(INFINITY), hi = gxm_point_all(-INFINITY);
    uint32_t held = 0; /* its bone */
    int32_t least = INT32_MAX, most = 0; /* of those vertices' weights, as bits: positive floats compare as whole numbers do */
    for (uint32_t v = first; v < first + count; v++) {
        const GxmPoint p = gxm_point(positions + v * 3u);
        const uint8_t *bone = boneIndices + v * 4u;
        const float *weight = boneWeights + v * 4u;
        int32_t whole[4];
        memcpy(whole, weight, sizeof whole);
        if (whole[0] > 0 && (uint32_t)(whole[1] | whole[2] | whole[3]) << 1 == 0u && bone[0] < bones) {
            least = whole[0] < least ? whole[0] : least;
            most = whole[0] > most ? whole[0] : most;
            if (bone[0] != held) {
                box[held][0] = gxm_point_min(box[held][0], lo), box[held][1] = gxm_point_max(box[held][1], hi);
                held = bone[0], lo = p, hi = p;
                continue;
            }
            lo = gxm_point_min(lo, p), hi = gxm_point_max(hi, p);
            continue;
        }
        float sum = 0.0f;
#pragma GCC unroll 4
        for (uint32_t k = 0; k < 4u; k++) {
            uint32_t bits; /* tested as an integer: a float comparison stalls the CPU for its flags */
            memcpy(&bits, &weight[k], sizeof bits);
            if (bits << 1 == 0u || bone[k] >= bones) continue;
            sum += weight[k];
            negative |= bits >> 31;
            slots |= 1u << k;
            GxmPoint *at = box[bone[k]];
            at[0] = gxm_point_min(at[0], p);
            at[1] = gxm_point_max(at[1], p);
        }
        b.weightMin = gxm_minf(b.weightMin, sum);
        b.weightMax = gxm_maxf(b.weightMax, sum);
    }
    if (bones > 0) box[held][0] = gxm_point_min(box[held][0], lo), box[held][1] = gxm_point_max(box[held][1], hi);
    if (most > 0) {
        float ends[2];
        memcpy(&ends[0], &least, sizeof least);
        memcpy(&ends[1], &most, sizeof most);
        b.weightMin = gxm_minf(b.weightMin, ends[0]), b.weightMax = gxm_maxf(b.weightMax, ends[1]);
    }
    if (negative) b.weightMin = -1.0f;
    while (slots >> b.weights != 0u) b.weights++;
    gxm_bone_spheres(&b, box, bones);
    free(box);
    return b;
}

/* The bounds of `count` buckets' vertices together, as gxm_bucket_bones gives them over all of those vertices. */
static inline GxmBucketBones gxm_bones_union(const GxmBucketBones *bucket, uint32_t count, uint32_t bones)
{
    GxmBucketBones b = {NULL, NULL, 0, INFINITY, -INFINITY, 1};
    GxmPoint (*box)[2] = malloc(bones * sizeof *box);
    for (uint32_t i = 0; i < bones; i++) box[i][0] = gxm_point_all(INFINITY), box[i][1] = gxm_point_all(-INFINITY);
    for (const GxmBucketBones *part = bucket; part < bucket + count; part++) {
        for (uint32_t i = 0; i < part->count; i++) {
            const float *lo = part->box[i], *hi = lo + 3;
            GxmPoint *at = box[part->sphere[i].bone];
            at[0] = gxm_point_min(at[0], gxm_point(lo));
            at[1] = gxm_point_max(at[1], gxm_point((const float[4]){hi[0], hi[1], hi[2], 0.0f}));
        }
        b.weightMin = gxm_minf(b.weightMin, part->weightMin);
        b.weightMax = gxm_maxf(b.weightMax, part->weightMax);
        if (part->weights > b.weights) b.weights = part->weights;
    }
    gxm_bone_spheres(&b, box, bones);
    free(box);
    return b;
}

/* A bone's sphere placed by its palette rows m: the four rows `by` at its centre, their own constants left out, and how far they reach over it. */
static inline void gxm_sphere_through(const GxmLanes by[4], const float *m, const GxmBoneSphere *s, GxmLanes *at, GxmLanes *extent)
{
    GxmLanes through[4];
    gxm_rows_through(by, m, through);
    *at = gxm_lanes_mla(gxm_lanes_mla(gxm_lanes_mla(through[3], through[0], gxm_lanes_all(s->centre[0])), through[1], gxm_lanes_all(s->centre[1])), through[2], gxm_lanes_all(s->centre[2]));
    const GxmLanes length2 = gxm_lanes_mla(gxm_lanes_mla(gxm_lanes_mul(through[0], through[0]), through[1], through[1]), through[2], through[2]);
    *extent = gxm_lanes_mul(gxm_lanes_root(length2), gxm_lanes_all(s->radius));
}

/* 1 when every point the bucket's vertices can reach lands beyond one side plane of the view (clip x or y past w or -w), skinned by the
 * palette (3 x 4 rows per bone, as gxm.c builds it) and seen through clip (4 x 4 rows). The vertex program puts a vertex at
 * sum of w_k B_k g: with s its weight sum, s times a mix of the B_k g, each within bone k's sphere placed by B_k; a plane's signed distance
 * is linear, so its least is s times the least over the placed spheres, at an end of the weight sums' range. Each must clear the plane by
 * more than 1e-5 of the magnitudes of the terms, as gxm_box_outside. */
static inline int gxm_spheres_outside(const GxmBucketBones *b, const float *palette, const float clip[16])
{
    if (b->weightMin < 0.0f || b->count == 0) return 0;
    GxmLanes by[4];
    gxm_view_sides(clip, by);
    const GxmLanes weightMin = gxm_lanes_all(b->weightMin), weightMax = gxm_lanes_all(b->weightMax), slack = gxm_lanes_all(1e-5f), farther = gxm_lanes_abs(by[3]);
    GxmLanes least = gxm_lanes_all(INFINITY), magnitude = gxm_lanes_all(0.0f);
    for (const GxmBoneSphere *s = b->sphere, *end = s + b->count; s < end; s++) {
        const float *m = palette + s->bone * 12u;
        GxmLanes at, extent;
        gxm_sphere_through(by, m, s, &at, &extent);
        const GxmLanes reach = {fabsf(s->centre[0]) + s->radius, fabsf(s->centre[1]) + s->radius, fabsf(s->centre[2]) + s->radius, 1.0f};
        least = gxm_lanes_min(least, gxm_lanes_sub(at, extent));
        magnitude = gxm_lanes_max(magnitude, gxm_rows_terms(by, m, reach));
        const GxmLanes nearest = gxm_lanes_add(gxm_lanes_min(gxm_lanes_mul(weightMin, least), gxm_lanes_mul(weightMax, least)), by[3]);
        if (!gxm_lanes_any_above(nearest, gxm_lanes_mul(slack, gxm_lanes_mla(farther, weightMax, magnitude)))) return 0;
    }
    return 1;
}

/* The least and the most of x / w and y / w over the bucket's vertices (seen: x, y, x, y), skinned and seen as in gxm_spheres_outside, of weights 0
 * or more and at least one bone. 0 when one may lie at the eye or behind it. A vertex is a mix of points of its bones' boxes, all times its weight
 * sum: with every w above 0 it lands within the box around where theirs do, however far apart the bones are. Bounding clip x, y and w over all
 * the bones first sets the nearest bone's w against the farthest one's x: a boss' shadow of 170 rows took 430. */
static inline int gxm_skin_seen(const GxmBucketBones *b, const float *palette, const float clip[16], float seen[4])
{
    GxmLanes by[4], left = gxm_lanes_all(INFINITY), right = gxm_lanes_all(-INFINITY), nearest = left;
    gxm_view_axes(clip, by);
    const GxmLanes weightMin = gxm_lanes_all(b->weightMin), weightMax = gxm_lanes_all(b->weightMax);
    for (uint32_t i = 0; i < b->count; i++) {
        const float *lo = b->box[i], *hi = lo + 3;
        GxmLanes through[4];
        gxm_rows_through(by, palette + b->sphere[i].bone * 12u, through);
        GxmLanes low = through[3], high = low;
        for (int k = 0; k < 3; k++) {
            const GxmLanes one = gxm_lanes_mul(through[k], gxm_lanes_all(lo[k])), other = gxm_lanes_mul(through[k], gxm_lanes_all(hi[k]));
            low = gxm_lanes_add(low, gxm_lanes_min(one, other));
            high = gxm_lanes_add(high, gxm_lanes_max(one, other));
        }
        low = gxm_lanes_add(gxm_lanes_min(gxm_lanes_mul(weightMin, low), gxm_lanes_mul(weightMax, low)), by[3]);
        high = gxm_lanes_add(gxm_lanes_max(gxm_lanes_mul(weightMin, high), gxm_lanes_mul(weightMax, high)), by[3]);
        const GxmLanes slack = gxm_lanes_mul(gxm_lanes_all(1e-5f), gxm_lanes_add(gxm_lanes_abs(low), gxm_lanes_abs(high))); /* this arithmetic's rounding against the vertex program's */
        low = gxm_lanes_sub(low, slack), high = gxm_lanes_add(high, slack);
        nearest = gxm_lanes_min(nearest, low);
        const GxmLanes near = gxm_lanes_inverse(GXM_LANES_AT(low, 2)), far = gxm_lanes_inverse(GXM_LANES_AT(high, 2));
        left = gxm_lanes_min(left, gxm_lanes_min(gxm_lanes_mul(low, near), gxm_lanes_mul(low, far)));
        right = gxm_lanes_max(right, gxm_lanes_max(gxm_lanes_mul(high, near), gxm_lanes_mul(high, far)));
    }
    float least[4], most[4], w[4];
    gxm_lanes_store(least, left);
    gxm_lanes_store(most, right);
    gxm_lanes_store(w, nearest);
    for (int k = 0; k < 2; k++) seen[k] = least[k], seen[k + 2] = most[k];
    return w[2] > 1e-6f;
}

/* gxm_box_farthest for the bucket's vertices, skinned by the palette as in gxm_spheres_outside. INFINITY when no sphere bounds them. */
static inline float gxm_spheres_farthest(const GxmBucketBones *b, const float *palette, const float clip[16])
{
    if (b->weightMin < 0.0f || b->count == 0) return INFINITY;
    const float *w = clip + 12;
    const GxmLanes w0 = gxm_lanes_all(w[0]), w1 = gxm_lanes_all(w[1]), w2 = gxm_lanes_all(w[2]);
    float most = -INFINITY, magnitude = 0.0f;
    for (const GxmBoneSphere *s = b->sphere, *end = s + b->count; s < end; s++) {
        const float *m = palette + s->bone * 12u;
        const GxmLanes a = gxm_lanes_mul(w0, gxm_lanes(m)), c = gxm_lanes_mul(w1, gxm_lanes(m + 4)), e = gxm_lanes_mul(w2, gxm_lanes(m + 8));
        float through[4], terms[4];
        gxm_lanes_store(through, gxm_lanes_add(gxm_lanes_add(a, c), e));
        gxm_lanes_store(terms, gxm_lanes_add(gxm_lanes_add(gxm_lanes_abs(a), gxm_lanes_abs(c)), gxm_lanes_abs(e)));
        float at = through[3], length2 = 0.0f, size = terms[3];
        for (int k = 0; k < 3; k++) {
            at += through[k] * s->centre[k];
            length2 += through[k] * through[k];
            size += terms[k] * (fabsf(s->centre[k]) + s->radius);
        }
        most = gxm_maxf(most, at + s->radius * sqrtf(length2));
        magnitude = gxm_maxf(magnitude, size);
    }
    return gxm_maxf(b->weightMin * most, b->weightMax * most) + w[3] + 1e-5f * (b->weightMax * magnitude + fabsf(w[3]));
}

/* A run of a cut draw's triangles in restore_alpha (gxm.c): one triangle, or two sharing an edge that make a convex quad (a PTank sprite), on
 * a w x h target in pixels (x right, y down), with the range of its z / w. `quad` is the run's outline, `at` the outline cut to the
 * target (none: no pixel). covers: its fragments pass wherever its outline holds a pixel centre and its depth test passes (no culling, z / w
 * inside (-1, 1)); depthTest: it tests depth (LESS_EQUAL), else passes at every pixel it covers. */
typedef struct {
    float quad[4][2], at[8][2];
    int corners, count;
    float zMin, zMax, box[4];
    uint8_t covers, depthTest;
} GxmRunCover;

/* `in` (count vertices, convex) cut to the half plane where coordinate axis is at least (sign 1) or at most (sign -1) edge. */
static inline int gxm_cut_half(const float in[][2], int count, int axis, float edge, float sign, float out[][2])
{
    int n = 0;
    for (int i = 0; i < count; i++) {
        const float *a = in[(i + count - 1) % count], *b = in[i];
        const float da = (a[axis] - edge) * sign, db = (b[axis] - edge) * sign;
        if ((da >= 0.0f) != (db >= 0.0f)) {
            const float t = da / (da - db);
            out[n][0] = a[0] + t * (b[0] - a[0]);
            out[n][1] = a[1] + t * (b[1] - a[1]);
            out[n][axis] = edge;
            n++;
        }
        if (db >= 0.0f) {
            out[n][0] = b[0];
            out[n][1] = b[1];
            n++;
        }
    }
    return n;
}

/* The run of `triangles` (1 or 2) triangles whose vertices p (clip x, y, z, w; three a triangle, in order) are given, as a GxmRunCover;
 * 0 for a run of any other shape, or with a vertex at w 0 or behind. */
static inline int gxm_run_cover(const float *const p[6], int triangles, float w, float h, int depthTest, int culled, GxmRunCover *out)
{
    if (triangles != 1 && triangles != 2) return 0;
    const float *corner[4];
    int corners = 3;
    if (triangles == 1) {
        corner[0] = p[0], corner[1] = p[1], corner[2] = p[2];
    } else {
        /* The quad's outline: the first triangle's vertex the second lacks, a shared one, the second's own, the other shared one. */
        int sharedA[3] = {0, 0, 0}, sharedB[3] = {0, 0, 0}, shared = 0;
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 3; b++)
                if (memcmp(p[a], p[3 + b], 4 * sizeof *p[a]) == 0) sharedA[a] = sharedB[b] = 1, shared++;
        if (shared != 2) return 0;
        int ownA = 0, ownB = 0;
        while (sharedA[ownA]) ownA++;
        while (sharedB[ownB]) ownB++;
        corner[0] = p[ownA], corner[1] = p[(ownA + 1) % 3], corner[2] = p[3 + ownB], corner[3] = p[(ownA + 2) % 3];
        corners = 4;
    }
    out->corners = corners;
    out->zMin = INFINITY, out->zMax = -INFINITY;
    for (int k = 0; k < corners; k++) {
        if (!(corner[k][3] > 0.0f)) return 0;
        out->quad[k][0] = (corner[k][0] / corner[k][3] + 1.0f) * 0.5f * w;
        out->quad[k][1] = (1.0f - corner[k][1] / corner[k][3]) * 0.5f * h;
        const float z = corner[k][2] / corner[k][3];
        out->zMin = gxm_minf(out->zMin, z);
        out->zMax = gxm_maxf(out->zMax, z);
    }
    float turn = 0.0f;
    for (int k = 0; k < corners; k++) {
        const float *a = out->quad[k], *b = out->quad[(k + 1) % corners], *c = out->quad[(k + 2) % corners];
        const float cross = (b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0]);
        if (cross == 0.0f || (turn != 0.0f && (cross > 0.0f) != (turn > 0.0f))) return 0;
        turn = cross;
    }
    float cut[2][8][2];
    int n = gxm_cut_half((const float (*)[2])out->quad, corners, 0, 0.0f, 1.0f, cut[0]);
    n = gxm_cut_half((const float (*)[2])cut[0], n, 0, w, -1.0f, cut[1]);
    n = gxm_cut_half((const float (*)[2])cut[1], n, 1, 0.0f, 1.0f, cut[0]);
    n = gxm_cut_half((const float (*)[2])cut[0], n, 1, h, -1.0f, out->at);
    out->count = n;
    out->box[0] = out->box[1] = INFINITY, out->box[2] = out->box[3] = -INFINITY;
    for (int k = 0; k < corners; k++) {
        out->box[0] = gxm_minf(out->box[0], out->quad[k][0]), out->box[2] = gxm_maxf(out->box[2], out->quad[k][0]);
        out->box[1] = gxm_minf(out->box[1], out->quad[k][1]), out->box[3] = gxm_maxf(out->box[3], out->quad[k][1]);
    }
    out->depthTest = (uint8_t)(depthTest != 0);
    out->covers = (uint8_t)(!culled && (!depthTest || (out->zMin > -1.0f && out->zMax < 1.0f)));
    return 1;
}

/* 1 when run back draws no fragment that run front, drawn earlier in restore_alpha's walk, did not: every pixel back can reach lies a pixel
 * inside front's outline, and front passes its depth test wherever back passes its own, with 1e-5 of z / w to spare for the interpolation's
 * rounding. */
static inline int gxm_run_hides(const GxmRunCover *front, const GxmRunCover *back)
{
    if (!front->covers || (front->depthTest && !(back->depthTest && front->zMax < back->zMin - 1e-5f))) return 0;
    const float margin = 1.0f;
    for (int k = 0; k < back->count; k++)
        if (back->at[k][0] < front->box[0] + margin || back->at[k][0] > front->box[2] - margin || back->at[k][1] < front->box[1] + margin ||
            back->at[k][1] > front->box[3] - margin)
            return 0;
    for (int e = 0; e < front->corners; e++) {
        const float *a = front->quad[e], *b = front->quad[(e + 1) % front->corners], *c = front->quad[(e + 2) % front->corners];
        const float ex = b[0] - a[0], ey = b[1] - a[1];
        /* inward: the side the next corner lies on */
        const float inward = ex * (c[1] - a[1]) - ey * (c[0] - a[0]) > 0.0f ? 1.0f : -1.0f;
        const float length = sqrtf(ex * ex + ey * ey);
        for (int k = 0; k < back->count; k++)
            if ((ex * (back->at[k][1] - a[1]) - ey * (back->at[k][0] - a[0])) * inward < margin * length) return 0;
    }
    return 1;
}

#endif
