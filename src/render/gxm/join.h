/* Neighbouring Im draws of one state as one sceGxmDraw: the pixels a draw can reach, and the indices of draws put one after another. A draw
 * of a two-pass alpha test (alphatest.h) is its passing half, then its failing half; joined, every passing half comes before every failing
 * one, which no pixel sees when no two of the draws reach the same pixel. Host test: tools/p3/tests/gxm_join_test.c. */
#ifndef P3_GXM_JOIN_H
#define P3_GXM_JOIN_H

#include <math.h>
#include <stdint.h>
#include "im2d.h"

/* How far the GPU's rounding may move an edge, in pixels: four of its 1/16 steps. */
#define GXM_JOIN_ROUNDING 0.25f

/* Pixels x0 to x1 and y0 to y1, the ends exclusive. */
typedef struct { float x0, y0, x1, y1; } GxmReach;

/* The pixels of a target whose centres a quad's triangles can cover. More vertices than a quad's, or one not in front of the eye: all. */
static inline GxmReach gxm_reach(const GxmImVertex *v, uint32_t count, float width, float height)
{
    GxmReach r = {0.0f, 0.0f, width, height};
    if (count == 0 || count > 4u) return r;
    float x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
    for (uint32_t i = 0; i < count; i++) {
        const float x = v[i].pos[0] / v[i].pos[3], y = v[i].pos[1] / v[i].pos[3];
        if (!(v[i].pos[3] > 0.0f && fabsf(x) < 1e6f && fabsf(y) < 1e6f)) return r;
        x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1;
        y0 = -y < y0 ? -y : y0, y1 = -y > y1 ? -y : y1;
    }
    /* the first centre at or past the low edge, the first past the high one */
    const float low = GXM_JOIN_ROUNDING + 0.5f, high = 0.5f - GXM_JOIN_ROUNDING;
    x0 = gxm_ceilf((x0 + 1.0f) * 0.5f * width - low), x1 = gxm_floorf((x1 + 1.0f) * 0.5f * width - high) + 1.0f;
    y0 = gxm_ceilf((y0 + 1.0f) * 0.5f * height - low), y1 = gxm_floorf((y1 + 1.0f) * 0.5f * height - high) + 1.0f;
    if (x0 > r.x0) r.x0 = x0;
    if (y0 > r.y0) r.y0 = y0;
    if (x1 < r.x1) r.x1 = x1;
    if (y1 < r.y1) r.y1 = y1;
    return r;
}

static inline int gxm_reach_none(GxmReach r) { return r.x0 >= r.x1 || r.y0 >= r.y1; }
static inline int gxm_reach_apart(GxmReach a, GxmReach b) { return a.x0 >= b.x1 || b.x0 >= a.x1 || a.y0 >= b.y1 || b.y0 >= a.y1; }

/* Draws' indices put one after another, into memory that is only written. A strip goes on to the next by repeating the last index and the
 * next's first: triangles with no area, and as each strip has an even number of indices, each triangle keeps its winding. */
typedef struct {
    uint16_t *to;
    uint32_t count, vertices;
    uint16_t last;
} GxmJoin;

static inline void gxm_join(GxmJoin *j, int strip, const uint16_t *indices, uint32_t count, uint32_t vertices)
{
    if (strip && j->count != 0) {
        j->to[j->count++] = j->last;
        j->to[j->count++] = (uint16_t)(j->vertices + indices[0]);
    }
    for (uint32_t i = 0; i < count; i++) j->to[j->count++] = (uint16_t)(j->vertices + indices[i]);
    j->last = (uint16_t)(j->vertices + indices[count - 1u]);
    j->vertices += vertices;
}

#endif
