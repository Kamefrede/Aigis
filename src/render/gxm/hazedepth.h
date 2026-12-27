/* A haze segment drawn against the depth of the solids in front of it on the haze target itself: which draws are its
 * solids, the view they are looked for in, and when it is taken over the redraw at full size: when the frame needs the time. Apart from gxm.c so that a host test
 * reaches it (tools/p3/tests/gxm_hazedepth_test.c). */
#ifndef P3_GXM_HAZEDEPTH_H
#define P3_GXM_HAZEDEPTH_H

#include <stdint.h>
#include <string.h>
#include "cover.h"

typedef struct {
    uint8_t main;       /* of the main target */
    uint8_t clear;
    uint8_t depthWrite;
    uint8_t tested;     /* its alpha test discards: it writes the depth of a part only its texture tells */
} GxmHazeDraw;
enum { GXM_HAZE_PASSED, GXM_HAZE_EMPTIED, GXM_HAZE_SOLID, GXM_HAZE_TESTED }; /* the solids last */

/* What a draw recorded before the segment does to the depth its layers meet: hides them (SOLID), hides them where its alpha test passes
 * (TESTED: drawn with its texture), empties what was there (EMPTIED), or nothing. The composite is all the main target gets, so one left out shows
 * every layer behind it. */
static inline int gxm_haze_solid(const GxmHazeDraw *d)
{
    if (!d->main || !d->depthWrite) return GXM_HAZE_PASSED;
    if (d->clear) return GXM_HAZE_EMPTIED;
    return d->tested ? GXM_HAZE_TESTED : GXM_HAZE_SOLID;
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

/* What the solids' depth can save of a segment: GXM_HAZE_REDRAW_NS per on-screen pixel of the layers nearer than the segment's farthest one, where
 * the composite's one depth can fail and theirs pass, less GXM_HAZE_SOLID_NS a solid's draw and GXM_HAZE_INDEX_NS an index. A segment is drawn
 * so from GXM_HAZE_DEPTH_LEAST_NS on, and in a frame that is heavy already from GXM_HAZE_DEPTH_KEEP_NS. */
#define GXM_HAZE_REDRAW_NS 1.0f
#define GXM_HAZE_SOLID_NS 2.0e3f
#define GXM_HAZE_INDEX_NS 25.0f
#define GXM_HAZE_DEPTH_LEAST_NS 1.0e6f
#define GXM_HAZE_DEPTH_KEEP_NS 0.5e6f
static inline float gxm_haze_depth_gain(float nearerPixels, uint32_t solids, uint32_t indices)
{
    return nearerPixels * GXM_HAZE_REDRAW_NS - (float)solids * GXM_HAZE_SOLID_NS - (float)indices * GXM_HAZE_INDEX_NS;
}

/* A texel spans fewer than `pixels` pixels along some direction, by the map from texels to pixels [m00 m01; m10 m11]: its smaller singular value is
 * under it. That value's square is the lesser root of t^2 - squares t + det^2, which t = pixels^2 is past where this is below 0, or past both roots. */
static inline int gxm_haze_fine(float m00, float m01, float m10, float m11, float pixels)
{
    const float squares = m00 * m00 + m01 * m01 + m10 * m10 + m11 * m11, det = m00 * m11 - m01 * m10, t = pixels * pixels;
    return (t - squares) * t + det * det < 0.0f || t * 2.0f > squares;
}

/* Where the scene stands nearer than a segment's farthest layer, by tiles of the target: the chance of it, from the bounds of the solids. Only
 * there does the composite's depth test fail and the layers have to be drawn again. */
#define GXM_HAZE_TILE 32
#define GXM_HAZE_TILES_X 30
#define GXM_HAZE_TILES_Y 17
typedef struct { float nearer[GXM_HAZE_TILES_Y][GXM_HAZE_TILES_X]; } GxmHazeTiles;

/* The tiles x0, y0, x1, y1 (ends exclusive) a box in pixels reaches; none when it is off the target. */
static inline void gxm_haze_tiles_of(const float box[4], int tiles[4])
{
    const float end[2] = {(float)GXM_HAZE_TILES_X, (float)GXM_HAZE_TILES_Y};
    for (int k = 0; k < 2; k++) {
        tiles[k] = (int)gxm_floorf(gxm_minf(gxm_maxf(box[k] / (float)GXM_HAZE_TILE, 0.0f), end[k]));
        tiles[k + 2] = (int)gxm_ceilf(gxm_minf(gxm_maxf(box[k + 2] / (float)GXM_HAZE_TILE, 0.0f), end[k]));
    }
}

/* The share of a solid's depth range, nearest to farthest (clip w), nearer than the farthest layer. Bounds that reach behind the camera hold it, and say
 * nothing of where the solid stands: 0. */
static inline float gxm_haze_nearer_share(float nearest, float farthest, float layer)
{
    if (!(nearest > 0.0f)) return 0.0f;
    if (!(farthest > nearest)) return 1.0f;
    return gxm_minf(gxm_maxf((layer - nearest) / (farthest - nearest), 0.0f), 1.0f);
}

/* A segment's layers by tile: the pixels they draw in each once gxm_haze_layers_sum has run, and until then each tile's step from the tiles left of it
 * and above it, so a box costs the same whatever it covers. The last row and column take the steps past the target. */
typedef struct { float pixels[GXM_HAZE_TILES_Y + 2][GXM_HAZE_TILES_X + 2]; } GxmHazeLayers;

/* The steps of how much of each tile the span from `from` to `to`, on the target, covers: at tile[0], the next, tile[1] and the next. */
static inline void gxm_haze_span(float from, float to, int tile[2], float step[4])
{
    tile[0] = (int)(from / (float)GXM_HAZE_TILE), tile[1] = (int)(to / (float)GXM_HAZE_TILE);
    step[1] = from - (float)(tile[0] * GXM_HAZE_TILE), step[0] = (float)GXM_HAZE_TILE - step[1];
    step[3] = -(to - (float)(tile[1] * GXM_HAZE_TILE)), step[2] = -(float)GXM_HAZE_TILE - step[3];
}

/* Adds a layer's pixels, spread evenly over its box: those on the target. */
static inline void gxm_haze_layers_add(GxmHazeLayers *l, const float box[4], float pixels)
{
    const float area = (box[2] - box[0]) * (box[3] - box[1]);
    const float x0 = gxm_maxf(box[0], 0.0f), x1 = gxm_minf(box[2], (float)(GXM_HAZE_TILES_X * GXM_HAZE_TILE));
    const float y0 = gxm_maxf(box[1], 0.0f), y1 = gxm_minf(box[3], (float)(GXM_HAZE_TILES_Y * GXM_HAZE_TILE));
    if (!(area > 0.0f) || !(x1 > x0) || !(y1 > y0)) return;
    int column[2], row[2];
    float across[4], down[4];
    gxm_haze_span(x0, x1, column, across);
    gxm_haze_span(y0, y1, row, down);
    const float each = pixels / area;
    for (int k = 0; k < 4; k++) {
        float *at = l->pixels[row[k >> 1] + (k & 1)], *left = at + column[0], *right = at + column[1];
        const float high = down[k] * each;
        left[0] += high * across[0], left[1] += high * across[1];
        right[0] += high * across[2], right[1] += high * across[3];
    }
}

static inline void gxm_haze_layers_sum(GxmHazeLayers *l)
{
    float above[GXM_HAZE_TILES_X] = {0};
    for (int y = 0; y < GXM_HAZE_TILES_Y; y++) {
        float row = 0.0f;
        for (int x = 0; x < GXM_HAZE_TILES_X; x++) {
            row += l->pixels[y][x];
            l->pixels[y][x] = above[x] += row;
        }
    }
}

/* A solid that is nearer with this chance, somewhere in each tile one of its boxes reaches. Returns how many more of the layers' pixels are drawn again
 * for it. */
static inline float gxm_haze_tiles_add(GxmHazeTiles *t, const GxmHazeLayers *l, const float (*box)[4], int count, float share)
{
    uint32_t reached[GXM_HAZE_TILES_Y] = {0};
    for (int i = 0; i < count; i++) {
        int in[4];
        gxm_haze_tiles_of(box[i], in);
        if (in[2] <= in[0]) continue;
        const uint32_t across = (1u << in[2]) - (1u << in[0]);
        for (int y = in[1]; y < in[3]; y++) reached[y] |= across;
    }
    float again = 0.0f;
    for (int y = 0; y < GXM_HAZE_TILES_Y; y++)
        for (uint32_t left = reached[y]; left != 0; left &= left - 1u) {
            const int x = __builtin_ctz(left);
            const float more = (1.0f - t->nearer[y][x]) * share;
            t->nearer[y][x] += more;
            again += more * l->pixels[y][x];
        }
    return again;
}

/* The boxes in pixels of a width x height target of what each face of the box [lo, hi], placed by rows and seen through clip as in
 * gxm_box_outside, shows on the target nearer than `far` (clip z / w). Returns how many show anything. */
static inline int gxm_haze_nearer_boxes(const float lo[3], const float hi[3], const float rows[12], const float clip[16], float far, float width,
                                        float height, float box[6][4])
{
    static const uint8_t face[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    const float plane[6][4] = {{0, 0, 1, 1}, {0, 0, -1, far}, {1, 0, 0, 1}, {-1, 0, 0, 1}, {0, 1, 0, 1}, {0, -1, 0, 1}};
    float corner[8][4];
    for (unsigned c = 0; c < 8u; c++) {
        const float g[3] = {(c & 1u) ? hi[0] : lo[0], (c & 2u) ? hi[1] : lo[1], (c & 4u) ? hi[2] : lo[2]};
        float world[3];
        for (int r = 0; r < 3; r++) world[r] = rows[r * 4] * g[0] + rows[r * 4 + 1] * g[1] + rows[r * 4 + 2] * g[2] + rows[r * 4 + 3];
        for (int r = 0; r < 4; r++) corner[c][r] = clip[r * 4] * world[0] + clip[r * 4 + 1] * world[1] + clip[r * 4 + 2] * world[2] + clip[r * 4 + 3];
    }
    int found = 0;
    for (int f = 0; f < 6; f++) {
        float at[2][10][4]; /* a plane adds one corner at most to a convex outline */
        int count = 4, now = 0;
        for (int i = 0; i < 4; i++) memcpy(at[0][i], corner[face[f][i]], sizeof at[0][i]);
        for (int p = 0; p < 6 && count > 0; p++) {
            int kept = 0;
            for (int i = 0; i < count; i++) {
                const float *a = at[now][i], *b = at[now][(i + 1) % count], *q = plane[p];
                const float in = q[0] * a[0] + q[1] * a[1] + q[2] * a[2] + q[3] * a[3], next = q[0] * b[0] + q[1] * b[1] + q[2] * b[2] + q[3] * b[3];
                if (in >= 0.0f) memcpy(at[!now][kept++], a, 4 * sizeof *a);
                if ((in >= 0.0f) == (next >= 0.0f) || kept == 10) continue;
                for (int k = 0; k < 4; k++) at[!now][kept][k] = a[k] + in / (in - next) * (b[k] - a[k]);
                kept++;
            }
            count = kept;
            now = !now;
        }
        if (count < 3) continue;
        float *out = box[found];
        out[0] = out[1] = INFINITY, out[2] = out[3] = -INFINITY;
        int before = 1;
        for (int i = 0; i < count; i++) {
            const float *a = at[now][i];
            if (!(a[3] > 0.0f)) before = 0;
            const float x = (a[0] / a[3] + 1.0f) * 0.5f * width, y = (1.0f - a[1] / a[3]) * 0.5f * height;
            out[0] = gxm_minf(out[0], x), out[1] = gxm_minf(out[1], y), out[2] = gxm_maxf(out[2], x), out[3] = gxm_maxf(out[3], y);
        }
        found += before;
    }
    return found;
}

/* A frame's GPU cost with its smoke redrawn, from what is known of its draws before any is drawn. */
typedef struct {
    float meshes;     /* mesh draws */
    float imPixels;   /* on-screen pixels of the blended Im draws of the main target outside the segments, a cut one's inside its cells */
    float meshPixels; /* of the boxes that hold the blended meshes there */
    float composites, layers, redrawn; /* of the segments' composites, of their layers, and of those drawn again, a subtracted one's by its weight */
} GxmHazeFrame;

/* Least squares over gpu-model.py's times of the 86 captures that have such smoke, all of it redrawn: 1.7 ms off (root mean square), 6.5 at most. */
#define GXM_HAZE_FRAME_NS 2.24e6f
#define GXM_HAZE_MESH_NS 27.0e3f
#define GXM_HAZE_IM_NS 2.31f
#define GXM_HAZE_MESH_PIXEL_NS 0.714f
#define GXM_HAZE_COMPOSITE_PIXEL_NS 3.26f
#define GXM_HAZE_LAYER_PIXEL_NS 0.309f
#define GXM_HAZE_REDRAWN_PIXEL_NS 1.056f
static inline float gxm_haze_frame_ns(const GxmHazeFrame *f)
{
    return GXM_HAZE_FRAME_NS + f->meshes * GXM_HAZE_MESH_NS + f->imPixels * GXM_HAZE_IM_NS + f->meshPixels * GXM_HAZE_MESH_PIXEL_NS + f->composites * GXM_HAZE_COMPOSITE_PIXEL_NS +
           f->layers * GXM_HAZE_LAYER_PIXEL_NS + f->redrawn * GXM_HAZE_REDRAWN_PIXEL_NS;
}

/* A quarter-size depth test leaves steps of 4 pixels on the outlines of solids, so it is taken when the frame is heavy without it: from
 * GXM_HAZE_HEAVY_NS on, until GXM_HAZE_CALM_FRAMES frames in a row are GXM_HAZE_CALM_NS or less.
 * The estimate reads up to 5.5 ms low (Dreamfest: 22.7 for 28.2), so the line is under the 24 ms a frame may cost: of the 75 captures with such smoke,
 * the 35 at or over it cost 24.1 ms or more in gpu-model.py, but one at 23.2. A replayed frame starts from {0}. */
#define GXM_HAZE_HEAVY_NS 21.0e6f
#define GXM_HAZE_CALM_NS 19.0e6f
#define GXM_HAZE_CALM_FRAMES 30u
typedef struct { uint8_t soft, calm, finer; } GxmHazeHold;
static inline int gxm_haze_soft(GxmHazeHold *h, float frameNs)
{
    if (frameNs >= GXM_HAZE_HEAVY_NS) h->soft = 1;
    h->calm = h->soft && frameNs <= GXM_HAZE_CALM_NS ? (uint8_t)(h->calm + 1u) : 0;
    if (h->calm >= GXM_HAZE_CALM_FRAMES) h->soft = h->calm = 0;
    return h->soft;
}

/* A heavy frame also draws additive layers of finer texels at a quarter of the size, when they cover the pixels that make it worth looking again.
 * The frames after it do too, for GXM_HAZE_CALM_FRAMES, so that a blast does not change its look from frame to frame; then one is judged anew. */
#define GXM_HAZE_FINER_PIXELS 1.0e6f
static inline int gxm_haze_finer(uint8_t *held, float frameNs)
{
    if (frameNs < GXM_HAZE_HEAVY_NS) return 0;
    *held = GXM_HAZE_CALM_FRAMES;
    return 1;
}
static inline int gxm_haze_finer_held(uint8_t *held)
{
    if (*held == 0) return 0;
    --*held;
    return 1;
}

#endif
