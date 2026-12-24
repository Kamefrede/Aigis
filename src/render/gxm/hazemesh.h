/* When a haze segment may take meshes as layers (gxm.c mark_mesh_layers). At a quarter of the frame's size a spell's fans lose their fine streaks
 * and step along their outlines: in Nyx's dark frames the rays turned to ropes. Under a flash neither shows. The dearest frames of the late
 * fights end in one, a flat quad over the screen that adds 235 of 255 levels to every pixel: the frame clamps, so whatever lies under it
 * parts by at most the other 20. Apart from gxm.c so that a host test reaches it (tools/p3/tests/gxm_hazemesh_test.c). */
#ifndef P3_GXM_HAZEMESH_H
#define P3_GXM_HAZEMESH_H

#include <math.h>
#include <stdint.h>
#include "im2d.h"

/* The least a flash adds to every channel: 25 levels are left. Nyx's and Death's add 0.92, the next brightest 0.88 and then 0.39. */
#define GXM_HAZE_WASH 0.9f
/* A smaller mesh saves about 0.1 ms at most by gpu-model.py. */
#define GXM_HAZE_MESH_PIXELS 65536.0f
/* The spells' fans and shells have 8 to 216, and rays split for their colour (gxm_gouraud_split) up to 512; more stay at full size. */
#define GXM_HAZE_MESH_TRIANGLES 512u

/* Two triangles that are the halves of one box over the whole screen, light enough at every corner. */
static inline int gxm_haze_washes(const GxmImVertex *vertex, const uint16_t corner[6])
{
    float box[4] = {INFINITY, INFINITY, -INFINITY, -INFINITY};
    for (int k = 0; k < 6; k++) {
        const GxmImVertex *v = &vertex[corner[k]];
        if (v->pos[3] != 1.0f) return 0;
        for (int c = 0; c < 3; c++)
            if (!(gxm_minf(v->col[c], 1.0f) * gxm_minf(v->col[3], 1.0f) >= GXM_HAZE_WASH)) return 0;
        for (int i = 0; i < 2; i++) box[i] = gxm_minf(box[i], v->pos[i]), box[i + 2] = gxm_maxf(box[i + 2], v->pos[i]);
    }
    if (box[0] > -1.0f || box[1] > -1.0f || box[2] < 1.0f || box[3] < 1.0f) return 0;
    for (int k = 0; k < 6; k++) {
        const float *p = vertex[corner[k]].pos;
        if ((p[0] != box[0] && p[0] != box[2]) || (p[1] != box[1] && p[1] != box[3])) return 0;
    }
    /* The corner each triangle leaves out: the two halves of a box leave out opposite ones, 1 and 8 or 2 and 4. */
    uint32_t left[2] = {15, 15};
    for (int k = 0; k < 6; k++) {
        const float *p = vertex[corner[k]].pos;
        left[k / 3] &= ~(1u << ((p[0] == box[2]) + 2 * (p[1] == box[3])));
    }
    return left[0] * left[1] == 8u;
}

#endif
