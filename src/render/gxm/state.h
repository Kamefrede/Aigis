/* The GXM context state gxm.c's draws ask for, sent only where it differs from what the context holds. A setter records what is wanted and
 * gxm_state_apply, before each sceGxmDraw, sends the differences, so a value set and set back between two draws costs no call. Include
 * psp2/gxm.h first (the host test, tools/p3/tests/gxm_state_test.c, has its own).
 * What it relies on: setting a program leaves the textures, streams and uniform buffers as they are, and a reserved default uniform buffer
 * serves every draw until the next reserve, as long as the program is the same. vitaGL, which runs on hardware, draws on the second. A kept
 * reserve is only ever used with the program it was reserved for. A scene starts from nothing known (gxm_state_begin). */
#ifndef P3_GXM_STATE_H
#define P3_GXM_STATE_H

#include <stdint.h>
#include <string.h>
#include "cover.h"

#define GXM_VERTEX_UNIFORMS 60u

/* A fragment program's uniforms (NULL: it has none of that name), and their values: the fog colour, the test, the factor. */
typedef struct { const SceGxmProgramParameter *fogColour, *test, *fix; } GxmFragmentParameters;

typedef struct {
    /* raster: SceGxmDepthFunc | SceGxmDepthWriteMode | SceGxmFragmentProgramMode | SceGxmCullMode | reference << 8, whose bits are apart;
     * stencil: SceGxmStencilFunc | write mask << 17 | compare mask << 9 | pass << 6 | depth fail << 3 | fail */
    uint32_t raster, stencil, clip[2];
    const SceGxmVertexProgram *vp;
    const SceGxmFragmentProgram *fp;
    const void *stream[2], *palette;
    const float *u; /* vertex uniforms, which stay in memory until the scene ends; wanted: NULL when the draw has none */
    float fragment[6];
} GxmStateValues;

typedef struct {
    GxmStateValues want, have;
    SceGxmTexture texture[2];
    unsigned stale;           /* 1 << unit: texture[unit] not sent */
    int fragmentReserved;     /* have.fragment is in the buffer reserved for have.fp */
    const SceGxmProgramParameter *vertexParameter;
    const GxmFragmentParameters *fragmentParameters; /* NULL: the draw's program has no uniforms */
} GxmState;

#define GXM_RASTER_CULL 3u
#define GXM_RASTER_REF 0xff00u
#define GXM_RASTER_DEPTH_FUNC 0x01c00000u
#define GXM_RASTER_DEPTH_WRITE (1u << 20)
#define GXM_RASTER_PROGRAM (1u << 21)

static inline void gxm_want_raster(GxmState *s, uint32_t field, uint32_t value) { s->want.raster = (s->want.raster & ~field) | value; }
static inline void gxm_want_stencil(GxmState *s, SceGxmStencilFunc func, SceGxmStencilOp fail, SceGxmStencilOp depthFail, SceGxmStencilOp pass,
                                    uint8_t compare, uint8_t write)
{
    s->want.stencil = (uint32_t)func | (uint32_t)write << 17 | (uint32_t)compare << 9 | (uint32_t)pass << 6 | (uint32_t)depthFail << 3 | (uint32_t)fail;
}
static inline void gxm_want_clip(GxmState *s, unsigned x0, unsigned y0, unsigned x1, unsigned y1)
{
    s->want.clip[0] = x0 | y0 << 16;
    s->want.clip[1] = x1 | y1 << 16;
}
static inline void gxm_want_texture(GxmState *s, unsigned unit, const SceGxmTexture *t)
{
    if (gxm_same_words(&s->texture[unit], t, sizeof *t / 4u)) return;
    s->texture[unit] = *t;
    s->stale |= 1u << unit;
}

static inline void gxm_send_raster(SceGxmContext *c, uint32_t v, uint32_t changed, unsigned *calls)
{
    if (changed & GXM_RASTER_DEPTH_FUNC) sceGxmSetFrontDepthFunc(c, (SceGxmDepthFunc)(v & GXM_RASTER_DEPTH_FUNC)), ++*calls;
    if (changed & GXM_RASTER_DEPTH_WRITE) sceGxmSetFrontDepthWriteEnable(c, (SceGxmDepthWriteMode)(v & GXM_RASTER_DEPTH_WRITE)), ++*calls;
    if (changed & GXM_RASTER_PROGRAM) sceGxmSetFrontFragmentProgramEnable(c, (SceGxmFragmentProgramMode)(v & GXM_RASTER_PROGRAM)), ++*calls;
    if (changed & GXM_RASTER_CULL) sceGxmSetCullMode(c, (SceGxmCullMode)(v & GXM_RASTER_CULL)), ++*calls;
    if (changed & GXM_RASTER_REF) sceGxmSetFrontStencilRef(c, (v & GXM_RASTER_REF) >> 8), ++*calls;
}
static inline void gxm_send_stencil(SceGxmContext *c, uint32_t v)
{
    sceGxmSetFrontStencilFunc(c, (SceGxmStencilFunc)(v & 0x0e000000u), (SceGxmStencilOp)(v & 7u), (SceGxmStencilOp)(v >> 3 & 7u),
                              (SceGxmStencilOp)(v >> 6 & 7u), (uint8_t)(v >> 9), (uint8_t)(v >> 17));
}
static inline void gxm_send_clip(SceGxmContext *c, const uint32_t clip[2])
{
    sceGxmSetRegionClip(c, SCE_GXM_REGION_CLIP_OUTSIDE, clip[0] & 0xffffu, clip[0] >> 16, clip[1] & 0xffffu, clip[1] >> 16);
}

/* After sceGxmBeginScene: the scene's first state sent whole, no test, no cull, no stencil; nothing else is taken to be set. The calls made. */
static inline unsigned gxm_state_begin(GxmState *s, SceGxmContext *c, unsigned width, unsigned height)
{
    unsigned calls = 2;
    memset(s, 0, sizeof *s);
    s->want.raster = (uint32_t)SCE_GXM_DEPTH_FUNC_ALWAYS | (uint32_t)SCE_GXM_DEPTH_WRITE_DISABLED;
    gxm_want_stencil(s, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 0xff, 0xff);
    gxm_want_clip(s, 0, 0, width - 1u, height - 1u);
    gxm_send_raster(c, s->want.raster, ~0u, &calls);
    gxm_send_stencil(c, s->want.stencil);
    gxm_send_clip(c, s->want.clip);
    s->have = s->want;
    return calls;
}

/* Before a draw: what it wants and the context does not hold. The calls made, for a caller that counts them. */
static inline __attribute__((always_inline)) unsigned gxm_state_apply(GxmState *s, SceGxmContext *c)
{
    GxmStateValues *want = &s->want, *have = &s->have;
    unsigned calls = 0;
    const uint32_t raster = want->raster ^ have->raster;
    if (raster != 0) gxm_send_raster(c, want->raster, raster, &calls), have->raster = want->raster;
    if (want->stencil != have->stencil) gxm_send_stencil(c, want->stencil), have->stencil = want->stencil, calls++;
    if (want->clip[0] != have->clip[0] || want->clip[1] != have->clip[1])
        gxm_send_clip(c, want->clip), memcpy(have->clip, want->clip, sizeof have->clip), calls++;
    if (want->vp != have->vp) sceGxmSetVertexProgram(c, want->vp), have->vp = want->vp, have->u = NULL, calls++;
    if (want->fp != have->fp) sceGxmSetFragmentProgram(c, want->fp), have->fp = want->fp, s->fragmentReserved = 0, calls++;
    for (unsigned k = 0; k < 2; k++)
        if (want->stream[k] != have->stream[k]) sceGxmSetVertexStream(c, k, want->stream[k]), have->stream[k] = want->stream[k], calls++;
    for (unsigned unit = 0; s->stale >> unit != 0; unit++)
        if (s->stale >> unit & 1u) sceGxmSetFragmentTexture(c, unit, &s->texture[unit]), calls++;
    s->stale = 0;
    if (want->u != NULL) {
        if (want->palette != have->palette) sceGxmSetVertexUniformBuffer(c, 0, want->palette), have->palette = want->palette, calls++;
        if (have->u == NULL || !gxm_same_words(want->u, have->u, GXM_VERTEX_UNIFORMS)) {
            void *buffer;
            sceGxmReserveVertexDefaultUniformBuffer(c, &buffer);
            sceGxmSetUniformDataF(buffer, s->vertexParameter, 0, GXM_VERTEX_UNIFORMS, want->u);
            have->u = want->u;
            calls += 2;
        }
        want->u = NULL;
    }
    const GxmFragmentParameters *f = s->fragmentParameters;
    if (f != NULL && !(s->fragmentReserved && gxm_same_words(want->fragment, have->fragment, sizeof have->fragment / 4u))) {
        void *buffer;
        sceGxmReserveFragmentDefaultUniformBuffer(c, &buffer);
        if (f->fogColour != NULL) sceGxmSetUniformDataF(buffer, f->fogColour, 0, 4, want->fragment), calls++;
        if (f->test != NULL) sceGxmSetUniformDataF(buffer, f->test, 0, 1, &want->fragment[4]), calls++;
        if (f->fix != NULL) sceGxmSetUniformDataF(buffer, f->fix, 0, 1, &want->fragment[5]), calls++;
        memcpy(have->fragment, want->fragment, sizeof have->fragment);
        s->fragmentReserved = 1;
        calls++;
    }
    s->fragmentParameters = NULL;
    return calls;
}

#endif
