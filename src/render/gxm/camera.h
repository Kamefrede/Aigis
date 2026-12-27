/* The recorded camera, its targets and its clears, as gxm.c reads them from the packet stream. Apart from gxm.c so that a host test reaches it
 * (tools/p3/tests/gxm_camera_test.c). */
#ifndef P3_GXM_CAMERA_H
#define P3_GXM_CAMERA_H

#include <stddef.h>
#include <stdint.h>

#include "../packet/p4pkt.h"

/* Whether a raster is a camera texture, which the game renders into and samples, and what it starts from: a 32-bit one that the game may have
 * written (a shadow map), or the 16-bit one a camera cut's crossfade copies the shown frame into, whose pixels only that copy ever writes.
 * It stays 512x256, as the PS2 fades a softer picture. It gets eight bits a channel, where the GS dithers to five. TEXA (AEM 0, TA1 0x80)
 * makes the alpha bit the copy sets 1.0, which is the alpha the copy leaves in the eight-bit surface too. */
typedef enum { GXM_TARGET_NONE, GXM_TARGET_EMPTY, GXM_TARGET_PIXELS } GxmTargetKind;

static inline GxmTargetKind gxm_target_kind(const P4PktRaster *r, int32_t mostWidth, int32_t mostHeight)
{
    const int cameraTexture = (r->type & 7u) == 5u; /* rwRASTERTYPECAMERATEXTURE */
    if (r->width <= 0 || r->height <= 0 || r->width > mostWidth || r->height > mostHeight) return GXM_TARGET_NONE;
    if (cameraTexture && (r->depth == 16 || (r->depth == 32 && r->pixelBytes == 0))) return GXM_TARGET_EMPTY;
    if (r->depth == 32 && r->pixelBytes > 0 && (uint32_t)r->stride >= (uint32_t)r->width * 4u && r->pixelBytes >= (uint32_t)r->stride * (uint32_t)r->height)
        return GXM_TARGET_PIXELS;
    return GXM_TARGET_NONE;
}

/* The GS samples a pixel at its integer coordinates, GXM at its centre: everything lands half a pixel of the width x height canvas further right
 * and down. The recorded Im3D vertices hold this shift already. A mesh without it is out of place under them, and on a floor seen at a slant
 * that is a depth: the hero's shadow lay behind the dorm's carpet. */
static inline void gxm_gs_centre(float rows[16], float width, float height)
{
    for (int col = 0; col < 4; col++) {
        rows[col] += rows[12 + col] / width;
        rows[4 + col] -= rows[12 + col] / height;
    }
}

/* World to clip on a width x height canvas, as p4gl_camera_object_matrix builds it (GL clip depth; camera +x is the screen's left). The layout
 * model scale is left out. Rows of a column-vector matrix. */
static inline void gxm_camera_matrix(const P4PktCamera *cam, float width, float height, float rows[16])
{
    const float *l = cam->frameLtm;
    const float n = cam->nearPlane, f = cam->farPlane;
    const float a = -1.0f / cam->viewWindow[0], b = 1.0f / cam->viewWindow[1];
    float view[3][4];

    for (int j = 0; j < 3; j++) {
        for (int i = 0; i < 3; i++) view[j][i] = l[j * 4 + i];
        view[j][3] = -(l[12] * l[j * 4] + l[13] * l[j * 4 + 1] + l[14] * l[j * 4 + 2]);
    }
    for (int col = 0; col < 4; col++) {
        rows[col] = a * view[0][col];
        rows[4 + col] = b * view[1][col];
    }
    if (cam->projection == 2u) {
        /* Parallel (the field's shadow cameras): no division by depth, w is 1 and depth is linear between the planes. */
        const float scale = 2.0f / (f - n), shift = -(f + n) / (f - n);
        for (int col = 0; col < 4; col++) {
            rows[8 + col] = scale * view[2][col] + (col == 3 ? shift : 0.0f);
            rows[12 + col] = col == 3 ? 1.0f : 0.0f;
        }
        gxm_gs_centre(rows, width, height);
        return;
    }
    const float bigA = (f + n) / (f - n), bigB = -2.0f * f * n / (f - n);
    for (int col = 0; col < 4; col++) {
        rows[8 + col] = bigA * view[2][col] + (col == 3 ? bigB : 0.0f);
        rows[12 + col] = view[2][col];
    }
    gxm_gs_centre(rows, width, height);
    if (cam->viewOffset[0] == 0.0f && cam->viewOffset[1] == 0.0f) return;
    /* The eye stands beside the window's middle by the offset at depth 1 (the Persona model beside the Compendium's text box). */
    const float kx = cam->viewOffset[0] / cam->viewWindow[0], ky = cam->viewOffset[1] / cam->viewWindow[1];
    for (int col = 0; col < 4; col++) {
        const float past = view[2][col] - (col == 3 ? 1.0f : 0.0f);
        rows[col] += kx * past;
        rows[4 + col] += ky * past;
    }
}

/* Whose clear a P4PKT_CLEAR is. The record names no camera, and the game clears a camera before it begins the camera's update: a clear
 * inside a pass is that pass's, one between passes the next pass's. */
typedef struct {
    int inPass;
    const P4PktClear *held;
} GxmClears;

/* 1 when the clear belongs to the current pass; 0 when it is held for the next. */
static inline int gxm_clear_is_current(GxmClears *c, const P4PktClear *clear)
{
    if (c->inPass) return 1;
    c->held = clear;
    return 0;
}

/* A pass begins: the clear held for it, or NULL. */
static inline const P4PktClear *gxm_clears_begin(GxmClears *c)
{
    const P4PktClear *held = c->held;
    c->inPass = 1;
    c->held = NULL;
    return held;
}

static inline void gxm_clears_end(GxmClears *c) { c->inPass = 0; }

#endif
