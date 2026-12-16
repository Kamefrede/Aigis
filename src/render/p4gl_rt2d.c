/* Rt2d 2D fill draws on OpenGL: the port replacement for the retail G3_2DFill pipeline node
 * (0x00471220), whose body is absent from the decomp and becomes a TRAP in this build.
 *
 * The retail Rt2d frame code (func_0046bd00, decomp/src/rw/rtanim.c) computes the bounding
 * rectangle of the shape's points (func_004ac020), its reciprocal width/height and the
 * interpolated brush colours and texture coordinates, and stores them in the fixed globals
 * 0x0095ef88..0x0095efc4. The node body (0x00471220) then builds the PS2 GS sprite packet
 * (func_00470e10) and kicks the DMA (func_004aae60 / func_004c2f30). The port keeps the
 * same globals and draws the rectangle with Im2D (func_004edba0), which samples the raster
 * currently bound in the render state and applies the same blend and alpha-test state.
 *
 * Brush layout, set by func_004a5470 (decomp/src/rw/rwext.c):
 *   +0x00  colour c3 (top-left),      +0x18 c2 - c3 (top edge delta)
 *   +0x30  colour c0 (bottom-left),   +0x48 c1 - c0 (bottom edge delta)
 *   +0x10  uv uv3 (top-left),         +0x28 uv2 - uv3
 *   +0x40  uv uv0 (bottom-left),      +0x58 uv1 - uv0
 * The GS packet sends colour0 + colourDelta in GS's top-left / bottom-right order; the port
 * keeps the four corners as the retail brush names them (c0 bottom-left .. c3 top-left). */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "p4gl.h"
#include "p4pc/gmem.h"

#define P4_RT2D_BRUSH 0x0095ef88u /* current Rt2d brush */
#define P4_RT2D_X0 0x0095efacu    /* rectangle left (func_0046bd00 stores func_004ac020's bounds) */
#define P4_RT2D_Y0 0x0095efb0u    /* rectangle top */
#define P4_RT2D_INV_W 0x0095efbcu /* 1 / (right - left) */
#define P4_RT2D_INV_H 0x0095efc0u /* 1 / (bottom - top) */

extern int32_t func_004edba0(int32_t primType, uint8_t *vertices, int32_t numVertices);

static void rt2d_vertex(P4Sky2Vertex *v, float x, float y, float u, float w, const float c[4])
{
    memset(v, 0, sizeof *v);
    v->x = x;
    v->y = y;
    v->z = 65535.0f - 100.0f; /* RwIm2DGetNearScreenZ() - 100, as H_Fade_Anim's fill quad uses */
    v->u = u;
    v->v = w;
    v->recipZ = 1.0f;
    memcpy(&v->r, c, 4 * sizeof(float));
}

/* Draw the current Rt2d 2D fill. Returns 1 when issued, 0 when the globals hold no usable rectangle. */
int p4gl_rt2d_fill_draw(void)
{
    const uint32_t brush = P4_G32(P4_RT2D_BRUSH);
    const float invW = P4_GF32(P4_RT2D_INV_W);
    const float invH = P4_GF32(P4_RT2D_INV_H);
    const float x0 = P4_GF32(P4_RT2D_X0);
    const float y0 = P4_GF32(P4_RT2D_Y0);
    float x1, y1;
    float c3[4], c2[4], c0[4], c1[4];
    float uv3[2], uv2[2], uv0[2], uv1[2];
    P4Sky2Vertex v[6];
    int i;

    if (brush == 0 || !(invW > 0.0f) || !(invH > 0.0f) || invW > 1e30f || invH > 1e30f) {
        return 0;
    }
    x1 = x0 + 1.0f / invW;
    y1 = y0 + 1.0f / invH;

    for (i = 0; i < 4; i++) {
        const uint32_t f = (uint32_t)i * 4u;
        c3[i] = P4_GF32(brush + 0x00u + f);
        c2[i] = c3[i] + P4_GF32(brush + 0x18u + f);
        c0[i] = P4_GF32(brush + 0x30u + f);
        c1[i] = c0[i] + P4_GF32(brush + 0x48u + f);
    }
    for (i = 0; i < 2; i++) {
        const uint32_t f = (uint32_t)i * 4u;
        uv3[i] = P4_GF32(brush + 0x10u + f);
        uv2[i] = uv3[i] + P4_GF32(brush + 0x28u + f);
        uv0[i] = P4_GF32(brush + 0x40u + f);
        uv1[i] = uv0[i] + P4_GF32(brush + 0x58u + f);
    }

    /* Two triangles: top-left, top-right, bottom-right / top-left, bottom-right, bottom-left. */
    rt2d_vertex(&v[0], x0, y0, uv3[0], uv3[1], c3);
    rt2d_vertex(&v[1], x1, y0, uv2[0], uv2[1], c2);
    rt2d_vertex(&v[2], x1, y1, uv1[0], uv1[1], c1);
    rt2d_vertex(&v[3], x0, y0, uv3[0], uv3[1], c3);
    rt2d_vertex(&v[4], x1, y1, uv1[0], uv1[1], c1);
    rt2d_vertex(&v[5], x0, y1, uv0[0], uv0[1], c0);
    func_004edba0(3, (uint8_t *)v, 6); /* rwPRIMTYPETRILIST */
    return 1;
}
