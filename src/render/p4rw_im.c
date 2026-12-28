/* RenderWare's Im2D and Im3D entry points for both renderer builds (p4rw_im.h). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4rw_im.h"
#include "packet/p4pkt.h"

/* RwPrimitiveType (decomp/include/rw/sky2/rwplcore.h). */
#define P4_PRIM_LINELIST 1
#define P4_PRIM_POLYLINE 2
#define P4_PRIM_TRILIST 3
#define P4_PRIM_TRISTRIP 4
#define P4_PRIM_TRIFAN 5

#define P4_IM3D_VERTEX_BYTES 36u
#define P4_IM3D_OFF_COLOR 12u
#define P4_IM3D_OFF_UV 28u

uint32_t p4rw_im_mode(int32_t primType)
{
    switch (primType) {
    case P4_PRIM_LINELIST: return P4_IM_LINES;
    case P4_PRIM_POLYLINE: return P4_IM_LINE_STRIP;
    case P4_PRIM_TRILIST: return P4_IM_TRIANGLES;
    case P4_PRIM_TRISTRIP: return P4_IM_TRIANGLE_STRIP;
    case P4_PRIM_TRIFAN: return P4_IM_TRIANGLE_FAN;
    default: return 0u;
    }
}

/* Vertex count valid for a u16 index buffer: 1..65536. */
static int vertex_count_ok(int32_t numVertices)
{
    return numVertices > 0 && numVertices <= 0x10000;
}

static int index_ok(int32_t index, int32_t numVertices)
{
    return index >= 0 && index < numVertices;
}

/* RwIm2DRenderLine (SkyIm2DRenderLine, FUN_004ECA60): one line between two vertices. */
int32_t func_004eca60(uint8_t *vertices, int32_t numVertices, int32_t vert1, int32_t vert2)
{
    uint16_t indices[2];

    if (vertices == NULL || !vertex_count_ok(numVertices)
        || !index_ok(vert1, numVertices) || !index_ok(vert2, numVertices)) {
        return 0;
    }
    indices[0] = (uint16_t)vert1;
    indices[1] = (uint16_t)vert2;
    return p4gl_im2d_submit(P4_IM_LINES, (const P4Sky2Vertex *)vertices, numVertices, indices, 2);
}

/* RwIm2DRenderTriangle (SkyIm2DRenderTriangle, FUN_004ECCE0): one triangle. */
int32_t func_004ecce0(uint8_t *vertices, int32_t numVertices, int32_t vert1, int32_t vert2,
                      int32_t vert3)
{
    uint16_t indices[3];

    if (vertices == NULL || !vertex_count_ok(numVertices)
        || !index_ok(vert1, numVertices) || !index_ok(vert2, numVertices)
        || !index_ok(vert3, numVertices)) {
        return 0;
    }
    indices[0] = (uint16_t)vert1;
    indices[1] = (uint16_t)vert2;
    indices[2] = (uint16_t)vert3;
    return p4gl_im2d_submit(P4_IM_TRIANGLES, (const P4Sky2Vertex *)vertices, numVertices, indices, 3);
}

static uint32_t im2d_mode(int32_t primType)
{
    const uint32_t mode = p4rw_im_mode(primType);

    if (mode == 0u) fprintf(stderr, "p4gl: Im2D primitive type %d not supported\n", (int)primType);
    return mode;
}

/* RwIm2DRenderPrimitive (SkyIm2DRenderPrimitive, FUN_004EDBA0): unindexed primitive list. */
int32_t func_004edba0(int32_t primType, uint8_t *vertices, int32_t numVertices)
{
    const uint32_t mode = im2d_mode(primType);

    if (mode == 0 || vertices == NULL || numVertices <= 0) {
        return 0;
    }
    return p4gl_im2d_submit(mode, (const P4Sky2Vertex *)vertices, numVertices, NULL, 0);
}

/* RwIm2DRenderIndexedPrimitive (SkyIm2DRenderIndexedPrimitive, FUN_004EEB50): indexed
 * primitive list. Indices are u16 (RwImVertexIndex); every index must be below numVertices. */
int32_t func_004eeb50(int32_t primType, uint8_t *vertices, int32_t numVertices,
                      uint16_t *indices, int32_t numIndices)
{
    const uint32_t mode = im2d_mode(primType);
    int32_t i;

    if (mode == 0 || vertices == NULL || indices == NULL || numIndices <= 0
        || !vertex_count_ok(numVertices)) {
        return 0;
    }
    for (i = 0; i < numIndices; ++i) {
        if (!index_ok((int32_t)indices[i], numVertices)) {
            fprintf(stderr, "p4gl: Im2D index %u out of range (%d vertices)\n",
                    (unsigned)indices[i], (int)numVertices);
            return 0;
        }
    }
    return p4gl_im2d_submit(mode, (const P4Sky2Vertex *)vertices, numVertices, indices, numIndices);
}

/* Writes the Im2D entry points into a device block. The core reads them from the block
 * REGISTER copies (see p4gl_device.c), so this runs before every copy. */
void p4gl_im2d_install(P4RwDevice *device)
{
    device->fpIm2DRenderLine = P4_FN_H2G(func_004eca60);
    device->fpIm2DRenderTriangle = P4_FN_H2G(func_004ecce0);
    device->fpIm2DRenderPrimitive = P4_FN_H2G(func_004edba0);
    device->fpIm2DRenderIndexedPrimitive = P4_FN_H2G(func_004eeb50);
}

int p4rw_im2d_alpha_all_zero(const P4Sky2Vertex *vertices, int32_t numVertices)
{
    for (int32_t i = 0; i < numVertices; i++) {
        if (vertices[i].a >= 0.5f) return 0;
    }
    return numVertices > 0;
}

/* bound: the sampler the GL backend bound the texture with; NULL in the packet build, which binds none. */
static void set_sampler(P4PktState *state, const uint32_t *bound)
{
    const uint32_t sampler = bound != NULL ? *bound : p4gl_im_sampler(state->texture);
    state->filter = sampler & 255u;
    state->addressU = (sampler >> 8) & 15u;
    state->addressV = (sampler >> 12) & 15u;
}

void p4rw_im2d_record(uint32_t mode, const P4Sky2Vertex *vertices, int32_t numVertices, const uint16_t *indices, int32_t numIndices,
                      uint32_t raster, const uint32_t *sampler, int ateOff, int zWrite)
{
    P4PktState state;

    if (!p4pkt_active()) return;
    p4pkt_state_now(&state);
    state.texture = raster;
    if (raster != 0u) set_sampler(&state, sampler);
    if (!p4gl_im2d_blends(raster)) state.alpha1 = 0u; /* Cs */
    if (ateOff) state.test1 &= ~1u;
    state.zWrite = (uint8_t)zWrite;
    state.cull = 1u;
    p4pkt_draw_im(&state, P4PKT_DRAW_IM2D, mode, vertices, (uint32_t)numVertices, sizeof *vertices, indices, (uint32_t)numIndices,
                  sizeof *indices);
}

static uint32_t rgba8(const float c[4])
{
    uint32_t packed = 0;

    for (int i = 0; i < 4; i++) {
        const float v = c[i] < 0.0f ? 0.0f : c[i] > 1.0f ? 1.0f : c[i];
        packed |= (uint32_t)lrintf(v * 255.0f) << (8 * i);
    }
    return packed;
}

void p4rw_im3d_record(uint32_t mode, const P4ClipVertex *verts, uint32_t numVerts, const void *indices, uint32_t indexSize, int32_t count,
                      const P4ClipDrawParams *dp, uint32_t raster, const uint32_t *sampler)
{
    P4PktState state;

    if (!p4pkt_active()) return;
    p4pkt_state_now(&state);
    state.texture = raster;
    if (raster != 0u) set_sampler(&state, sampler);
    state.materialColour = rgba8(dp->color);
    if (dp->own) {
        state.alpha1 = dp->blend ? (uint32_t)dp->alpha : 0u;
        state.alphaFix = dp->blend ? (uint32_t)(dp->alpha >> 32) & 255u : 0x80u;
        state.test1 = dp->test;
        state.zTest = (uint8_t)(dp->zTest != 0);
        state.zWrite = (uint8_t)(dp->zWrite != 0);
        state.cull = 1u;
    }
    p4pkt_draw_im(&state, P4PKT_DRAW_IM3D, mode, verts, numVerts, sizeof *verts, indices, indices != NULL ? (uint32_t)count : 0u, indexSize);
}

static P4ClipVertex *sClip;   /* transformed vertices of the open Transform/End pair */
static uint32_t sCount;       /* vertices in sClip */
static uint32_t sCapacity;    /* allocated vertices in sClip */
static int sUploaded;         /* the GL build's vertex buffer holds sClip */

static float f32_at(const uint8_t *base, size_t off)
{
    float value;

    memcpy(&value, base + off, sizeof value);
    return value;
}

/* Copies numVerts vertices and moves them to clip space. numVerts is the 16-bit count the retail
 * transform node reads, so the caller passes the truncated value. */
int p4gl_im3d_transform(const void *verts, uint32_t numVerts, const void *ltm, uint32_t flags)
{
    const uint8_t *src = verts;
    const void *camera = p4gl_camera_current();
    float m[4][4];
    float mvp[16];
    uint32_t i;

    (void)flags; /* the Transform flags carry nothing the clip-space copy needs (ALLOPAQUE leaves the alpha alone, see the header) */
    sCount = 0;
    sUploaded = 0;
    if (camera == NULL) {
        fprintf(stderr, "p4gl_im3d: RwIm3DTransform outside a camera update\n");
        return 0;
    }
    if (!p4gl_camera_object_matrix(ltm, camera, m, mvp)) {
        return 0;
    }
    if (numVerts > sCapacity) {
        P4ClipVertex *grown = realloc(sClip, (size_t)numVerts * sizeof *grown);

        if (grown == NULL) {
            fprintf(stderr, "p4gl_im3d: cannot allocate %u vertices\n", (unsigned)numVerts);
            return 0;
        }
        sClip = grown;
        sCapacity = numVerts;
    }
    for (i = 0; i < numVerts; i++) {
        const uint8_t *v = src + (size_t)i * P4_IM3D_VERTEX_BYTES;
        P4ClipVertex *out = &sClip[i];
        const float x = f32_at(v, 0);
        const float y = f32_at(v, 4);
        const float z = f32_at(v, 8);
        int r;

        for (r = 0; r < 4; r++) {
            out->pos[r] = mvp[r] * x + mvp[4 + r] * y + mvp[8 + r] * z + mvp[12 + r];
        }
        out->col[0] = v[P4_IM3D_OFF_COLOR + 0] / 255.0f;
        out->col[1] = v[P4_IM3D_OFF_COLOR + 1] / 255.0f;
        out->col[2] = v[P4_IM3D_OFF_COLOR + 2] / 255.0f;
        out->col[3] = v[P4_IM3D_OFF_COLOR + 3] / 255.0f;
        out->uv[0] = f32_at(v, P4_IM3D_OFF_UV);
        out->uv[1] = f32_at(v, P4_IM3D_OFF_UV + 4);
    }
    sCount = numVerts;
    return 1;
}

void p4gl_im3d_end(void)
{
    sCount = 0;
    sUploaded = 0;
}

int p4gl_im3d_draw(int32_t primType, const uint16_t *indices, int32_t numIndices)
{
    const uint32_t mode = p4rw_im_mode(primType);
    P4ClipDrawParams dp;
    int32_t i;

    if (mode == 0) {
        return 0;
    }
    if (indices != NULL) {
        if (numIndices <= 0) {
            return 1;
        }
        for (i = 0; i < numIndices; i++) {
            if ((uint32_t)indices[i] >= sCount) {
                fprintf(stderr, "p4gl_im3d: index %u out of range (%u vertices)\n",
                        (unsigned)indices[i], (unsigned)sCount);
                return 0;
            }
        }
    } else if (sCount == 0) {
        return 1;
    }
    memset(&dp, 0, sizeof dp);
    dp.raster = p4gl_render_state(P4GL_RS_TEXTURERASTER);
    dp.color[0] = dp.color[1] = dp.color[2] = dp.color[3] = 1.0f;
    return p4gl_im3d_submit(mode, sClip, sCount, &sUploaded, indices, (uint32_t)sizeof(uint16_t), numIndices, &dp);
}

int p4gl_clip_draw_triangles(const P4ClipVertex *verts, uint32_t numVerts, const uint32_t *indices,
                             uint32_t numIndices, const P4ClipDrawParams *params)
{
    int uploaded = 0;
    uint32_t i;

    if (numIndices == 0 || numVerts == 0) {
        return 1;
    }
    for (i = 0; i < numIndices; i++) {
        if (indices[i] >= numVerts) {
            fprintf(stderr, "p4gl_clip_draw: index %u out of range (%u vertices)\n",
                    (unsigned)indices[i], (unsigned)numVerts);
            return 0;
        }
    }
    sUploaded = 0;   /* the draw replaced the shared vertex buffer */
    return p4gl_im3d_submit(P4_IM_TRIANGLES, verts, numVerts, &uploaded, indices, (uint32_t)sizeof(uint32_t), (int32_t)numIndices, params);
}

/* func_0049c8c0 (retail 0x0049C8C0), the RwIm3D platform pipeline setup that func_0049c6c0 calls.
 * Retail builds the fast-transform pipe (func_0049c810) and takes the Im3D render pipes from the
 * RpPDS registry (RpPDSGetPipe ids 4, 6, 5 and 7), stores them at +0x1c..+0x3c of the Im3D state
 * block (0x8872E0 + *(gp-18000)) and registers them (0x410a40, 0x410ab0). The Im3D entry points
 * (overrides/00410420.c and the other five) never execute those pipelines, so nothing reads them and
 * the setup is a success without building them. The decomp's copy of this function is in the
 * excluded code1_003c_cw119.c, so this is a port-owned definition. */
int32_t func_0049c8c0(void)
{
    return 1;
}

void p4rw_im3d_context_lost(void)
{
    sUploaded = 0;
}
