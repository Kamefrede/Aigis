/* Lists of particle sprites (gxm.c add_im), as pure functions so a host test reaches them (tools/p3/tests/gxm_sprites_test.c, which holds the
 * code by triangles they must match to the bit). A particle tank hands over each sprite as four vertices and two triangles: one depth, one
 * colour, its whole texture. Read once and known to be so, a list needs no later step to ask it of every triangle again. */
#ifndef P3_GXM_SPRITES_H
#define P3_GXM_SPRITES_H

#include <math.h>
#include <stdint.h>
#include <string.h>
#include "im2d.h"

#define GXM_SPRITE_CORNERS 4u
#define GXM_SPRITE_INDICES 6u
#define GXM_SPRITE_FLOATS 10u /* P4ClipVertex: clip position, colour, texture coordinates */

/* The fog factor of a vertex at clip w: 1 at w = farPlane - span and nearer, 0 at farPlane; span 0 is no fog. */
typedef struct { float farPlane, span; } GxmSpriteFog;

/* A list of indices whose every six are one sprite's two triangles (0 2 1, 0 3 2) over four vertices of one z, one w and one colour,
 * with texture coordinates (0, 0), (1, 0), (1, 1), (0, 1): writes each sprite's own four vertices, colours times material, one sprite after
 * another, and their order. Vertices no index names are left behind, and so is a sprite in front of the near plane (z < -w, or w <= 0), which has
 * one depth and so shows nowhere: a bath's steam drifts through the camera, and one puff behind it kept the whole list from the quarter-size target
 * (Kyoto, 21 ms of a frame's 47 on a Vita). kept: the sprites written. alphaMin: as gxm_alpha_min over them. Returns 0 for any other list, with
 * out, order and kept undefined. */
static inline int gxm_sprites_read(GxmImVertex *out, uint16_t *order, const float *vertices, uint32_t vertexCount, const uint32_t *indices,
                                   uint32_t sprites, GxmFour material, GxmSpriteFog fog, uint32_t *kept, float *alphaMin)
{
    if (sprites == 0 || vertexCount < GXM_SPRITE_CORNERS) return 0;
    const uint32_t lastFirst = vertexCount - GXM_SPRITE_CORNERS;
    const GxmFour leftUv = gxm_four(0.0f, 0.0f, 1.0f, 0.0f), rightUv = gxm_four(1.0f, 1.0f, 0.0f, 1.0f);
    GxmBits other = gxm_four_differ(leftUv, leftUv);
    GxmFour leastColour = gxm_four_all(INFINITY);
    uint32_t otherOrder = 0, pair = 0; /* the sprite's first vertex, in both halves */
    float factor = 1.0f, *to = out->pos;
    for (uint32_t s = 0; s < sprites; s++, indices += GXM_SPRITE_INDICES) {
        const uint32_t first = indices[0];
        if (first > lastFirst) return 0;
        otherOrder |= (indices[1] - first) ^ 2u;
        otherOrder |= (indices[2] - first) ^ 1u;
        otherOrder |= indices[3] ^ first;
        otherOrder |= (indices[4] - first) ^ 3u;
        otherOrder |= indices[5] ^ indices[1];

        const float *v = vertices + first * GXM_SPRITE_FLOATS;
        const GxmFour p0 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmFour c0 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmTwo t0 = gxm_two_load(v);
        v = gxm_moved_on(v + 2);
        const GxmFour p1 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmFour c1 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmTwo t1 = gxm_two_load(v);
        v = gxm_moved_on(v + 2);
        const GxmFour p2 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmFour c2 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmTwo t2 = gxm_two_load(v);
        v = gxm_moved_on(v + 2);
        const GxmFour p3 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmFour c3 = gxm_four_load(v);
        v = gxm_moved_on(v + 4);
        const GxmTwo t3 = gxm_two_load(v);
        const GxmFour depths = gxm_four_highs(p0, p1);
        other = gxm_bits_or(other, gxm_bits_or(gxm_four_differ(depths, gxm_four_halves(depths)), gxm_four_differ(depths, gxm_four_highs(p2, p3))));
        other = gxm_bits_or(other, gxm_bits_or(gxm_four_differ(c0, c1), gxm_bits_or(gxm_four_differ(c0, c2), gxm_four_differ(c0, c3))));
        other = gxm_bits_or(other, gxm_bits_or(gxm_four_differ(gxm_two_beside(t0, t1), leftUv), gxm_four_differ(gxm_two_beside(t2, t3), rightUv)));
        const float w = gxm_four_get(p0, 3);
        if (!(w > 0.0f) || gxm_four_get(p0, 2) < -w) continue;
        const uint32_t two[3] = {pair + (2u << 16), pair + 1u, pair + 3u + (2u << 16)};
        memcpy(order, &two[0], 4), memcpy(order + 2, &two[1], 4), memcpy(order + 4, &two[2], 4);
        pair += GXM_SPRITE_CORNERS * 0x10001u;
        order += GXM_SPRITE_INDICES;
        const GxmFour colour = gxm_four_mul(c0, material);
        leastColour = gxm_four_min(leastColour, colour);
        if (fog.span != 0.0f) factor = gxm_minf(gxm_maxf((fog.farPlane - w) / fog.span, 0.0f), 1.0f);

#define GXM_SPRITE_CORNER(p, t)                                                                                                                      \
    gxm_four_store(to, p), to = gxm_moved(to + 4);                                                                                                   \
    gxm_four_store(to, colour), to = gxm_moved(to + 4);                                                                                              \
    gxm_two_store(to, t), to = gxm_moved(to + 2);                                                                                                    \
    *to = factor, to = gxm_moved(to + 1)
        GXM_SPRITE_CORNER(p0, t0);
        GXM_SPRITE_CORNER(p1, t1);
        GXM_SPRITE_CORNER(p2, t2);
        GXM_SPRITE_CORNER(p3, t3);
#undef GXM_SPRITE_CORNER
    }
    *alphaMin = gxm_alpha_min(1.0f, gxm_four_get(leastColour, 3));
    *kept = (pair & 0xffffu) / GXM_SPRITE_CORNERS;
    return otherOrder == 0 && !gxm_bits_any(other);
}

/* A sprite on its target: its corners in pixels, and twice the area of each of its triangles. */
typedef struct { float at[4][2], twice[2]; } GxmSprite;

static inline GxmSprite gxm_sprite_place(const GxmImVertex corner[4], float width, float height)
{
    GxmSprite s;
    const float w = corner[0].pos[3];
#pragma GCC unroll 4
    for (int k = 0; k < 4; k++) {
        s.at[k][0] = (corner[k].pos[0] / w + 1.0f) * 0.5f * width;
        s.at[k][1] = (1.0f - corner[k].pos[1] / w) * 0.5f * height;
    }
    s.twice[0] = fabsf(gxm_support_cross(s.at[0], s.at[2], s.at[1]));
    s.twice[1] = fabsf(gxm_support_cross(s.at[0], s.at[3], s.at[2]));
    return s;
}

/* Triangle t's map from UV to pixels, its slopes in the order of gxm_support_map's map[1], [2], [4], [5]. The texture's corners at the
 * sprite's make them differences of its edges. */
static inline void gxm_sprite_slopes(const GxmSprite *s, int t, float slope[4])
{
    const float *o = s->at[0], *across = s->at[2], *side = s->at[t == 0 ? 1 : 3];
    for (int k = 0; k < 2; k++) {
        const float whole = across[k] - o[k], edge = side[k] - o[k];
        slope[k * 2 + t] = edge;
        slope[k * 2 + 1 - t] = whole - edge;
    }
}

/* gxm_support_map of a sprite's two triangles. */
static inline int gxm_sprite_map(const GxmSprite *s, float margin, float map[6], float *a, float *b)
{
    const int best = s->twice[1] > s->twice[0];
    if (!(s->twice[best] > 0.0f)) return 0;
    float slope[4], strays[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    gxm_sprite_slopes(s, best, slope);
#pragma GCC unroll 2
    for (int k = 0; k < 2; k++) {
        const float at = s->at[0][k], u = slope[k * 2], v = slope[k * 2 + 1];
        map[k * 3] = at;
        map[k * 3 + 1] = u;
        map[k * 3 + 2] = v;
        strays[1] += fabsf(at + u - s->at[1][k]);
        strays[2] += fabsf(at + u + v - s->at[2][k]);
        strays[3] += fabsf(at + v - s->at[3][k]);
    }
    const float stray = gxm_maxf(strays[1], gxm_maxf(strays[2], strays[3]));
    if (stray > 1.0f) return 0;
    const float grow = margin + stray, jacobian = fabsf(slope[0] * slope[3] - slope[1] * slope[2]);
    *a = grow * (fabsf(slope[3]) + fabsf(slope[1])) / jacobian;
    *b = grow * (fabsf(slope[2]) + fabsf(slope[0])) / jacobian;
    return 1;
}

/* The box that holds a sprite's corners: x0, y0, x1, y1. */
static inline void gxm_sprite_box(const GxmSprite *s, float box[4])
{
    const GxmTwo a = gxm_two_load(s->at[0]), b = gxm_two_load(s->at[1]), c = gxm_two_load(s->at[2]), d = gxm_two_load(s->at[3]);
    gxm_two_store(box, gxm_two_min(gxm_two_min(a, b), gxm_two_min(c, d)));
    gxm_two_store(box + 2, gxm_two_max(gxm_two_max(a, b), gxm_two_max(c, d)));
}

/* The same of its triangle t alone. */
static inline void gxm_sprite_half_box(const GxmSprite *s, int t, float box[4])
{
    const GxmTwo a = gxm_two_load(s->at[0]), b = gxm_two_load(s->at[2]), c = gxm_two_load(s->at[t == 0 ? 1 : 3]);
    gxm_two_store(box, gxm_two_min(a, gxm_two_min(b, c)));
    gxm_two_store(box + 2, gxm_two_max(a, gxm_two_max(b, c)));
}

/* The box of each row reached, as x0 and -x1, so that one minimum widens both ends. Rows no box reached stay at infinity. */
#define GXM_ROWS_MOST 34
typedef struct { float end[GXM_ROWS_MOST][2]; } GxmRows;

static inline void gxm_rows_clear(GxmRows *r)
{
    for (int k = 0; k < GXM_ROWS_MOST; k++) r->end[k][0] = r->end[k][1] = INFINITY;
}

/* Widens rows first to end - 1 to x0 and x1. */
static inline void gxm_rows_widen(GxmRows *r, int first, int end, float x0, float x1)
{
    const GxmFour both = gxm_four(x0, -x1, x0, -x1);
    float *row = r->end[first], *const last = r->end[end];
    for (; row + 4 <= last; row += 4) gxm_four_store(row, gxm_four_min(gxm_four_load(row), both));
    if (row < last) gxm_two_store(row, gxm_two_min(gxm_two_load(row), gxm_two(x0, -x1)));
}

/* The rows as x0 and x1; 0 and 0 where none was reached. */
static inline void gxm_rows_spans(const GxmRows *r, int rows, float (*span)[2])
{
    for (int k = 0; k < rows; k++) {
        const int reached = r->end[k][0] < INFINITY;
        span[k][0] = reached ? r->end[k][0] : 0.0f;
        span[k][1] = reached ? -r->end[k][1] : 0.0f;
    }
}

#endif
