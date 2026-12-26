/* Rt2d 2D fill draws on OpenGL: the port replacement for the retail G3_2DFill pipeline node
 * (0x00471220), whose body is absent from the decomp and becomes a TRAP in this build.
 *
 * The retail Rt2d frame code (func_0046bd00, decomp/src/rw/rtanim.c) leaves the shape in the
 * fixed globals 0x0095ef88..0x0095efc4: the brush, the path's nodes (0x18 bytes each, x at +4,
 * y at +8), the bounds of those nodes and the vertex count of the strip. The node body
 * (0x00471220 -> func_00470e10) sends them to VU1 as one triangle strip that walks the path
 * from both ends: node 0, node last, node 1, node last-1, ... (a path's closing node is not
 * part of it). The port keeps the same globals and draws that strip with Im2D (func_004edba0),
 * which samples the raster bound in the render state and applies the same blend and alpha test.
 *
 * Rt2d coordinates have their origin at the BOTTOM left, y up: the game converts its screen
 * positions on the way in (uttmxDrawCutInFrame passes 448 - y). The strip goes through the top
 * of the Rt2d CTM stack; the game's window is the whole 640x448 canvas (every caller passes
 * func_004a9f20 0,0,640,448; the words it keeps at 0x0095ef70 are not that window).
 *
 * Retail then takes the canvas into the camera's space (func_004aae60): it fills the extent that
 * func_004aa410 stored at 0x0095ee74, in the middle of the camera's view window. That extent is
 * the whole view window (twice RwCamera.viewWindow), so screen x = x and screen y = 448 - y,
 * except where the 16:9 layout changes it (config/widescreen_sites.tsv, 004aa444 and 004aa460):
 * the canvas is then scaled about the middle of the screen. A band across the whole canvas still reaches both edges (rt2d_band.h).
 *
 * Brush layout, set by func_004a5470 (decomp/src/rw/rwext.c), its corners named in Rt2d's
 * y-up space and interpolated over the bounds of the untransformed path:
 *   +0x00  colour c3 (top-left),      +0x18 c2 - c3 (top edge delta)
 *   +0x30  colour c0 (bottom-left),   +0x48 c1 - c0 (bottom edge delta)
 *   +0x10  uv uv3 (top-left),         +0x28 uv2 - uv3
 *   +0x40  uv uv0 (bottom-left),      +0x58 uv1 - uv0 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "p4gl.h"
#include "p4pc/gmem.h"
#include "rt2d_band.h"

#define P4_RT2D_BRUSH 0x0095ef88u /* current Rt2d brush */
#define P4_RT2D_FRONT 0x0095ef98u /* first node of the path: the front chain of the strip */
#define P4_RT2D_BACK 0x0095ef9cu  /* the last node that is not the closing one: the back chain, walked downwards */
#define P4_RT2D_X0 0x0095efacu    /* bounds of the path (func_0046bd00 stores func_004ac020's): least x */
#define P4_RT2D_Y0 0x0095efb0u    /* least y */
#define P4_RT2D_INV_W 0x0095efbcu /* 1 / width */
#define P4_RT2D_INV_H 0x0095efc0u /* 1 / height */
#define P4_RT2D_COUNT 0x0095efc4u /* vertices of the strip (even) */
#define P4_RT2D_CTM_TOP 0x0095ee70u   /* Rt2d CTM stack: index of the top (func_004aaa60 pushes, func_004aad50 pops) */
#define P4_RT2D_CTM_STACK 0x0095edf0u /* guest pointer to the RwMatrix of each level (func_004aae00 translates the top) */
#define P4_RT2D_EXTENT_X 0x0095ee74u  /* the canvas's extent in the camera's view window (func_004aa410) */
#define P4_RT2D_EXTENT_Y 0x0095ee78u
#define P4_RT2D_CAMERA 0x0095ef84u    /* the RwCamera func_004aa410 took them from */
#define P4_RWCAMERA_VIEW_WINDOW 0x68u /* half the view window: x, y */
#define P4_RT2D_NODE 0x18u
#define RT2D_CHUNK 64 /* strip vertices per Im2D draw */

extern int32_t func_004edba0(int32_t primType, uint8_t *vertices, int32_t numVertices);

typedef struct Rt2dBrush {
    float c3[4], c2[4], c0[4], c1[4];
    float uv3[2], uv2[2], uv0[2], uv1[2];
} Rt2dBrush;

/* One strip vertex: the path node at `node`, coloured and textured by its place in the path's bounds, moved by the CTM. x is still the canvas's. */
static void rt2d_vertex(P4Sky2Vertex *v, uint32_t node, const Rt2dBrush *b, const float bounds[4], const float ctm[6],
                        float scaleY)
{
    const float x = P4_GF32(node + 4u);
    const float y = P4_GF32(node + 8u);
    const float s = (x - bounds[0]) * bounds[2];
    const float t = (y - bounds[1]) * bounds[3];
    const float tx = x * ctm[0] + y * ctm[2] + ctm[4];
    const float ty = x * ctm[1] + y * ctm[3] + ctm[5];
    float colour[4];
    float uv[2];
    int i;

    memset(v, 0, sizeof *v);
    v->x = tx;
    v->y = 224.0f - (ty - 224.0f) * scaleY;
    v->z = 65535.0f - 100.0f; /* RwIm2DGetNearScreenZ() - 100, as H_Fade_Anim's fill quad uses */
    v->recipZ = 1.0f;
    for (i = 0; i < 4; i++) {
        const float top = b->c3[i] + s * (b->c2[i] - b->c3[i]);
        const float bottom = b->c0[i] + s * (b->c1[i] - b->c0[i]);

        colour[i] = bottom + t * (top - bottom);
    }
    memcpy(&v->r, colour, sizeof colour);
    for (i = 0; i < 2; i++) {
        const float top = b->uv3[i] + s * (b->uv2[i] - b->uv3[i]);
        const float bottom = b->uv0[i] + s * (b->uv1[i] - b->uv0[i]);

        uv[i] = bottom + t * (top - bottom);
    }
    v->u = uv[0];
    v->v = uv[1];
}

/* Draw the current Rt2d 2D fill. Returns 1 when issued, 0 when the globals hold no usable shape. */
int p4gl_rt2d_fill_draw(void)
{
    const uint32_t brush = P4_G32(P4_RT2D_BRUSH);
    const uint32_t front = P4_G32(P4_RT2D_FRONT);
    const uint32_t back = P4_G32(P4_RT2D_BACK);
    const uint32_t count = P4_G32(P4_RT2D_COUNT);
    const uint32_t top = P4_G32(P4_RT2D_CTM_TOP);
    const float bounds[4] = {P4_GF32(P4_RT2D_X0), P4_GF32(P4_RT2D_Y0), P4_GF32(P4_RT2D_INV_W), P4_GF32(P4_RT2D_INV_H)};
    const uint32_t camera = P4_G32(P4_RT2D_CAMERA);
    float scale[2];
    float ctm[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    Rt2dBrush b;
    P4Sky2Vertex v[RT2D_CHUNK];
    uint32_t i, first;

    if (brush == 0 || front == 0 || back < front || count < 3u || count > 4096u
        || !(bounds[2] > 0.0f) || !(bounds[3] > 0.0f) || bounds[2] > 1e30f || bounds[3] > 1e30f) {
        return 0;
    }
    if (camera == 0 || !(P4_GF32(camera + P4_RWCAMERA_VIEW_WINDOW) > 0.0f) || !(P4_GF32(camera + P4_RWCAMERA_VIEW_WINDOW + 4u) > 0.0f)) {
        return 0;
    }
    scale[0] = P4_GF32(P4_RT2D_EXTENT_X) / (2.0f * P4_GF32(camera + P4_RWCAMERA_VIEW_WINDOW));
    scale[1] = P4_GF32(P4_RT2D_EXTENT_Y) / (2.0f * P4_GF32(camera + P4_RWCAMERA_VIEW_WINDOW + 4u));
    if (top < 32u) {
        const uint32_t matrix = P4_G32(P4_RT2D_CTM_STACK + top * 4u);

        if (matrix != 0) { /* RwMatrix: right at +0, up at +0x10, pos at +0x30 */
            ctm[0] = P4_GF32(matrix);
            ctm[1] = P4_GF32(matrix + 4u);
            ctm[2] = P4_GF32(matrix + 0x10u);
            ctm[3] = P4_GF32(matrix + 0x14u);
            ctm[4] = P4_GF32(matrix + 0x30u);
            ctm[5] = P4_GF32(matrix + 0x34u);
        }
    }

    for (i = 0; i < 4; i++) {
        const uint32_t f = i * 4u;
        b.c3[i] = P4_GF32(brush + 0x00u + f);
        b.c2[i] = b.c3[i] + P4_GF32(brush + 0x18u + f);
        b.c0[i] = P4_GF32(brush + 0x30u + f);
        b.c1[i] = b.c0[i] + P4_GF32(brush + 0x48u + f);
    }
    for (i = 0; i < 2; i++) {
        const uint32_t f = i * 4u;
        b.uv3[i] = P4_GF32(brush + 0x10u + f);
        b.uv2[i] = b.uv3[i] + P4_GF32(brush + 0x28u + f);
        b.uv0[i] = P4_GF32(brush + 0x40u + f);
        b.uv1[i] = b.uv0[i] + P4_GF32(brush + 0x58u + f);
    }

    /* the strip front0, back0, front1, back1, ...; a long one in pieces that share their last pair */
    for (first = 0; first + 2u < count; first += RT2D_CHUNK - 2) {
        const uint32_t n = count - first < RT2D_CHUNK ? count - first : RT2D_CHUNK;

        for (i = 0; i < n; i++) {
            const uint32_t k = first + i;
            const uint32_t node = (k & 1u) == 0u ? front + (k / 2u) * P4_RT2D_NODE : back - (k / 2u) * P4_RT2D_NODE;

            rt2d_vertex(&v[i], node, &b, bounds, ctm, scale[1]);
        }
        if (count != 4u || !rt2d_band(v, scale[0])) {
            for (i = 0; i < n; i++) {
                v[i].x = 320.0f + (v[i].x - 320.0f) * scale[0];
            }
        }
        func_004edba0(4, (uint8_t *)v, (int32_t)n); /* rwPRIMTYPETRISTRIP */
    }
    return 1;
}
