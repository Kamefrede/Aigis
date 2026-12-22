/* Which camera-texture passes (the field's shadow maps) need a sceGxm scene. Apart from gxm.c so that a host test reaches it
 * (tools/p3/tests/gxm_maps_test.c). */
#ifndef P3_GXM_MAPS_H
#define P3_GXM_MAPS_H

#include <string.h>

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

#endif
