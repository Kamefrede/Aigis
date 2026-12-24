/* Which meshes a haze segment may take as layers (gxm.c mark_mesh_layers). A mesh drawn at a quarter of the frame's size shows it at its own
 * outline alone, where its colour stops: so it is judged by the light on the edges only one of its triangles has. Where that is at most
 * GXM_HAZE_EDGE_LEVELS of 255 the steps of the target's pixels there do not show. Texels finer than the target soften and are
 * let through: glows/soft4.png, Nyx's and Death's fans at both sizes. Apart from gxm.c so that a host test reaches it
 * (tools/p3/tests/gxm_hazemesh_test.c). */
#ifndef P3_GXM_HAZEMESH_H
#define P3_GXM_HAZEMESH_H

#include <stdint.h>
#include <string.h>
#include "cover.h"

#define GXM_HAZE_EDGE_LEVELS 16.0f
/* A smaller mesh saves about 0.1 ms at most by gpu-model.py. */
#define GXM_HAZE_MESH_PIXELS 65536.0f
/* The spells' fans and shells have 8 to 216; more stay at full size. */
#define GXM_HAZE_EDGE_TRIANGLES 256u
#define GXM_HAZE_EDGE_SLOTS 2048u /* a power of two, over twice the sides */
/* The places an edge is looked at. */
#define GXM_HAZE_EDGE_STEPS 8

typedef struct {
    const float *positions, *uv; /* uv NULL: `level` is not looked up, every texel counts as 1 */
    const uint8_t *prelit;       /* NULL: white */
    int lit;                     /* its colour counts as white: the lights are the frame's */
    int doubled;                 /* MV_PRELIT_SCALE */
    const uint8_t *texels;       /* indices a row after a row, 8 bits each, or 4 with the first in the low half */
    int width, height, deep;     /* deep: 8 bits */
    const float *level;          /* by index: the texel's largest channel times its alpha, 0 to 1 */
} GxmHazeMesh;

static inline int gxm_haze_same_place(const float *p, const float *q) { return p[0] == q[0] && p[1] == q[1] && p[2] == q[2]; }

static inline uint32_t gxm_haze_place(const float *p)
{
    const float at[3] = {p[0] + 0.0f, p[1] + 0.0f, p[2] + 0.0f}; /* -0 as 0 */
    uint32_t bits[3];
    memcpy(bits, at, sizeof bits);
    uint32_t mix = (bits[0] * 0x9e3779b1u ^ bits[1]) * 0x85ebca77u;
    mix = (mix ^ mix >> 15 ^ bits[2]) * 0xc2b2ae3du;
    return mix ^ mix >> 13;
}

static inline void gxm_haze_vertex(const GxmHazeMesh *m, uint32_t v, float light[3])
{
    const uint8_t *c = m->prelit != NULL ? m->prelit + v * 4u : NULL;
    const float alpha = c != NULL ? (float)c[3] / 255.0f : 1.0f;
    for (int k = 0; k < 3; k++) {
        const float whole = m->lit || c == NULL ? 1.0f : gxm_minf(1.0f, (float)c[k] * (m->doubled ? 2.0f : 1.0f) / 255.0f);
        light[k] = whole * alpha;
    }
}

/* A texture repeats. */
static inline int gxm_haze_texel(float at, int size)
{
    const int k = (int)gxm_floorf((at - gxm_floorf(at)) * (float)size);
    return k < size ? k : size - 1;
}

static inline void gxm_haze_edge(const GxmHazeMesh *m, uint32_t a, uint32_t b, float most[3])
{
    float from[3], to[3];
    gxm_haze_vertex(m, a, from);
    gxm_haze_vertex(m, b, to);
    for (int k = 0; k <= GXM_HAZE_EDGE_STEPS; k++) {
        const float t = (float)k / (float)GXM_HAZE_EDGE_STEPS;
        float texel = 1.0f;
        if (m->uv != NULL) {
            const float *p = m->uv + a * 2u, *q = m->uv + b * 2u;
            const int x = gxm_haze_texel(p[0] + t * (q[0] - p[0]), m->width), y = gxm_haze_texel(p[1] + t * (q[1] - p[1]), m->height);
            const int index = m->deep ? m->texels[y * m->width + x] : m->texels[y * (m->width / 2) + x / 2] >> (x & 1) * 4 & 15;
            texel = m->level[index];
        }
        for (int c = 0; c < 3; c++) most[c] = gxm_maxf(most[c], (from[c] + t * (to[c] - from[c])) * texel);
    }
}

/* The most of each channel, colour times alpha times texel with the material left out, on the edges only one of the triangles has, sides told apart by where
 * their ends are. A triangle with two corners in one place covers nothing and has no edge. At most GXM_HAZE_EDGE_TRIANGLES. */
static inline void gxm_haze_edges(const GxmHazeMesh *m, const uint16_t *index, uint32_t triangles, float most[3])
{
    static struct { uint16_t a, b; uint32_t count; } side[GXM_HAZE_EDGE_SLOTS];
    memset(side, 0, sizeof side);
    most[0] = most[1] = most[2] = 0.0f;
    for (uint32_t t = 0; t < triangles; t++) {
        const uint16_t *v = index + t * 3u;
        const float *p[3] = {m->positions + v[0] * 3u, m->positions + v[1] * 3u, m->positions + v[2] * 3u};
        if (gxm_haze_same_place(p[0], p[1]) || gxm_haze_same_place(p[1], p[2]) || gxm_haze_same_place(p[2], p[0])) continue;
        for (int k = 0; k < 3; k++) {
            const int n = (k + 1) % 3;
            uint32_t slot = (gxm_haze_place(p[k]) + gxm_haze_place(p[n])) % GXM_HAZE_EDGE_SLOTS;
            for (; side[slot].count != 0; slot = (slot + 1u) % GXM_HAZE_EDGE_SLOTS) {
                const float *a = m->positions + side[slot].a * 3u, *b = m->positions + side[slot].b * 3u;
                if ((gxm_haze_same_place(a, p[k]) && gxm_haze_same_place(b, p[n])) || (gxm_haze_same_place(a, p[n]) && gxm_haze_same_place(b, p[k]))) break;
            }
            side[slot].a = v[k], side[slot].b = v[n];
            side[slot].count++;
        }
    }
    for (uint32_t slot = 0; slot < GXM_HAZE_EDGE_SLOTS; slot++)
        if (side[slot].count == 1) gxm_haze_edge(m, side[slot].a, side[slot].b, most);
}

/* The mesh's outline is faint enough under this frame's material. */
static inline int gxm_haze_edge_soft(const float most[3], const float material[4])
{
    const float level = gxm_maxf(material[0] * most[0], gxm_maxf(material[1] * most[1], material[2] * most[2])) * material[3] * 255.0f;
    return level <= GXM_HAZE_EDGE_LEVELS;
}

#endif
