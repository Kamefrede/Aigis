/* Which camera-texture passes (the field's shadow maps) need a sceGxm scene, and which share one. Apart from gxm.c so that a host test reaches it
 * (tools/p3/tests/gxm_maps_test.c). */
#ifndef P3_GXM_MAPS_H
#define P3_GXM_MAPS_H

#include <stdint.h>
#include <string.h>

#define GXM_MAP_SIZE 128 /* a map's width and height: whole tiles, so that a region clip parts two maps */
#define GXM_MAP_ROWS 8   /* the maps one above the other in the maps' surface: a field's four and those of the field before it */
#define GXM_MAPS_JOINED 4 /* the most in one scene: what the main depth surface's 544 rows hold */

/* What the last scene submitted for a target leaves in it, once the GPU gets there: scenes run in the order they are submitted, so a frame
 * in flight changes nothing. All 0 for a target no scene has drawn since its texels were uploaded. */
typedef struct {
    int clear; /* nothing but `colour` */
    float colour[4];
} GxmTargetHeld;

/* 1 when a pass needs its scene. clear: the colour of a pass that is one clear of every channel and no other draw; NULL for any other. */
static inline int gxm_target_needs_scene(GxmTargetHeld *held, const float clear[4])
{
    if (clear != NULL && held->clear && memcmp(held->colour, clear, sizeof held->colour) == 0) return 0;
    held->clear = clear != NULL;
    if (clear != NULL) memcpy(held->colour, clear, sizeof held->colour);
    return 1;
}

typedef struct {
    int row;          /* its target's row in the maps' surface, -1 for a target elsewhere */
    uint32_t sampled; /* 1 << row of each map its draws sample */
} GxmMapPass;

/* How many of the passes from pass[0] on one scene draws, at least 1; *top: the lowest of their rows. A scene stores every tile it spans, so
 * the rows are all different and leave no gap. A draw samples what an earlier scene stored, never its own scene's maps. */
static inline unsigned gxm_maps_joined(const GxmMapPass *pass, unsigned count, int *top)
{
    unsigned joined = 1;
    uint32_t rows = 0, sampled = 0;
    *top = pass[0].row;
    for (unsigned n = 0; n < count && n < GXM_MAPS_JOINED && pass[n].row >= 0; n++) {
        const uint32_t row = 1u << pass[n].row;
        if (rows & row) break;
        rows |= row;
        sampled |= pass[n].sampled;
        if (rows & sampled) break;
        const uint32_t lowest = rows & -rows;
        if ((rows + lowest) & rows) continue; /* a gap, which a later pass may fill */
        joined = n + 1;
        for (*top = 0; !(rows >> *top & 1u);) ++*top;
    }
    return joined;
}

#endif
