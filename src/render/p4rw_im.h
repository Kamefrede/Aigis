/* What both renderer builds read of RenderWare's immediate-mode entries, with no graphics API: the Im2D and Im3D entry points, their
 * checks, the Im3D vertex copy and what a recorded Im2D or Im3D draw carries. Each build supplies the submit functions below: the GL
 * build draws (p4gl_im2d.c, p4gl_im3d.c), the packet build records (front/draw_packet.c). */
#ifndef P4RW_IM_H
#define P4RW_IM_H

#include <stdint.h>

#include "p4gl.h"

/* A draw's primitive, as the packets record it: the values of GL's enums, so the two builds' streams compare. */
#define P4_IM_LINES 1u
#define P4_IM_LINE_STRIP 3u
#define P4_IM_TRIANGLES 4u
#define P4_IM_TRIANGLE_STRIP 5u
#define P4_IM_TRIANGLE_FAN 6u

/* RwPrimitiveType (decomp/include/rw/sky2/rwplcore.h) to P4_IM_*; 0 for a type the entries do not take. */
uint32_t p4rw_im_mode(int32_t primType);

/* The Im2D entry points (RwIm2DRenderLine, ...Triangle, ...Primitive, ...IndexedPrimitive). */
int32_t func_004eca60(uint8_t *vertices, int32_t numVertices, int32_t vert1, int32_t vert2);
int32_t func_004ecce0(uint8_t *vertices, int32_t numVertices, int32_t vert1, int32_t vert2, int32_t vert3);
int32_t func_004edba0(int32_t primType, uint8_t *vertices, int32_t numVertices);
int32_t func_004eeb50(int32_t primType, uint8_t *vertices, int32_t numVertices, uint16_t *indices, int32_t numIndices);

/* Per build: one checked Im2D draw (indices NULL: numVertices in order). */
int32_t p4gl_im2d_submit(uint32_t mode, const P4Sky2Vertex *vertices, int32_t numVertices, const uint16_t *indices, int32_t numIndices);

/* Per build: one checked Im3D or PTank draw of clip-space vertices. indexSize is 2 or 4; `*uploaded` says whether the GL build's
 * vertex buffer already holds verts. */
int p4gl_im3d_submit(uint32_t mode, const P4ClipVertex *verts, uint32_t numVerts, int *uploaded, const void *indices, uint32_t indexSize,
                     int32_t count, const P4ClipDrawParams *dp);

int p4rw_im2d_alpha_all_zero(const P4Sky2Vertex *vertices, int32_t numVertices);

/* Records an Im2D draw when a stream is open. sampler: the filter and address modes bound (RwTexture.filterAddressing), or NULL for
 * the one the draw would be bound with (p4gl_im_sampler). */
void p4rw_im2d_record(uint32_t mode, const P4Sky2Vertex *vertices, int32_t numVertices, const uint16_t *indices, int32_t numIndices,
                      uint32_t raster, const uint32_t *sampler, int ateOff, int zWrite);

/* Records an Im3D draw when a stream is open; raster is 0 for an untextured draw. */
void p4rw_im3d_record(uint32_t mode, const P4ClipVertex *verts, uint32_t numVerts, const void *indices, uint32_t indexSize, int32_t count,
                      const P4ClipDrawParams *dp, uint32_t raster, const uint32_t *sampler);

/* The GL build's context went: its vertex buffer no longer holds the Im3D vertices. */
void p4rw_im3d_context_lost(void);

#endif
