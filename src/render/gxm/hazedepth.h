/* A haze segment drawn against the depth of the solids in front of it on the haze target itself: which draws are its
 * solids, the view they are looked for in, and when that costs less than the redraw at full size. Apart from gxm.c so that a host test
 * reaches it (tools/p3/tests/gxm_hazedepth_test.c). */
#ifndef P3_GXM_HAZEDEPTH_H
#define P3_GXM_HAZEDEPTH_H

#include <stdint.h>
#include <string.h>

typedef struct {
    uint8_t main;       /* of the main target */
    uint8_t clear;
    uint8_t depthWrite;
    uint8_t tested;     /* its alpha test discards: it writes the depth of a part only its texture tells */
} GxmHazeDraw;
enum { GXM_HAZE_PASSED, GXM_HAZE_SOLID, GXM_HAZE_EMPTIED };

/* What a draw recorded before the segment does to the depth its layers meet: hides them (SOLID), empties what was there (EMPTIED), or nothing.
 * An alpha-tested draw is left out, so a layer behind its opaque part shows over it; a bucket's triangles whose alpha always passes are a draw
 * of their own, untested (split_solid), and count. */
static inline int gxm_haze_solid(const GxmHazeDraw *d)
{
    if (!d->main || !d->depthWrite) return GXM_HAZE_PASSED;
    if (d->clear) return GXM_HAZE_EMPTIED;
    return d->tested ? GXM_HAZE_PASSED : GXM_HAZE_SOLID;
}

/* clip (4 x 4 rows, world to clip) with the box x0, y0, x1, y1 of a width x height target as its whole view: cover.h gxm_box_outside and
 * gxm_spheres_outside then tell what lies outside the box. */
static inline void gxm_haze_view(const float clip[16], const uint16_t box[4], float width, float height, float view[16])
{
    const float w = (float)(box[2] - box[0]) / width, h = (float)(box[3] - box[1]) / height;
    const float x = (float)(box[0] + box[2]) / width - 1.0f, y = 1.0f - (float)(box[1] + box[3]) / height;
    memcpy(view, clip, 16 * sizeof *view);
    for (int k = 0; k < 4; k++) {
        view[k] = (clip[k] - x * clip[12 + k]) / w;
        view[4 + k] = (clip[4 + k] - y * clip[12 + k]) / h;
    }
}

/* clip with the farthest depth of a segment's layers, `far` (clip z / w, 1 at most), as the right side of its whole view: gxm_box_outside and
 * gxm_spheres_outside then tell what lies wholly behind every layer, and hides none. */
static inline void gxm_haze_behind_view(const float clip[16], float far, float view[16])
{
    memcpy(view, clip, 16 * sizeof *view);
    for (int k = 0; k < 4; k++) {
        view[k] = clip[8 + k] - far * clip[12 + k] + clip[12 + k];
        view[4 + k] = 0.0f;
    }
}

/* The redraw at full size costs GXM_HAZE_REDRAW_NS per on-screen pixel of the layers nearer than the segment's farthest one, where the composite's
 * one depth can fail and theirs pass: 0.8 to 1.0 at the six Kyoto captures by gpu-model.py, which counts the pixels redrawn. A solid's depth costs
 * GXM_HAZE_SOLID_NS a draw and GXM_HAZE_INDEX_NS an index. The route is taken from GXM_HAZE_DEPTH_LEAST_NS on: it softens the edge of a solid
 * before the haze over a pixel of the target, so a small gain does not pay for it. */
#define GXM_HAZE_REDRAW_NS 1.0f
#define GXM_HAZE_SOLID_NS 2.0e3f
#define GXM_HAZE_INDEX_NS 25.0f
#define GXM_HAZE_DEPTH_LEAST_NS 2.0e6f
static inline int gxm_haze_depth_pays(float nearerPixels, uint32_t solids, uint32_t indices)
{
    return nearerPixels * GXM_HAZE_REDRAW_NS - (float)solids * GXM_HAZE_SOLID_NS - (float)indices * GXM_HAZE_INDEX_NS >= GXM_HAZE_DEPTH_LEAST_NS;
}

#endif
