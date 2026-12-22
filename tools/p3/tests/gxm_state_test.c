/* cc -std=c11 -O2 -Wall -Wextra -Werror tools/p3/tests/gxm_state_test.c -o gxm_state_test && ./gxm_state_test
 * Random wants and draws through state.h, over a model of the GXM context that starts every scene with nothing set: each draw must see exactly
 * what it wants, in uniform buffers reserved for the programs it draws with. gxm_state_broken.sh: the variants it must catch. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What state.h uses of psp2/gxm.h, with its values. */
typedef enum { SCE_GXM_DEPTH_FUNC_LESS_EQUAL = 0x00c00000, SCE_GXM_DEPTH_FUNC_ALWAYS = 0x01c00000 } SceGxmDepthFunc;
typedef enum { SCE_GXM_DEPTH_WRITE_ENABLED = 0, SCE_GXM_DEPTH_WRITE_DISABLED = 0x00100000 } SceGxmDepthWriteMode;
typedef enum { SCE_GXM_FRAGMENT_PROGRAM_ENABLED = 0, SCE_GXM_FRAGMENT_PROGRAM_DISABLED = 0x00200000 } SceGxmFragmentProgramMode;
typedef enum { SCE_GXM_CULL_NONE, SCE_GXM_CULL_CW, SCE_GXM_CULL_CCW } SceGxmCullMode;
typedef enum { SCE_GXM_STENCIL_FUNC_EQUAL = 0x04000000, SCE_GXM_STENCIL_FUNC_ALWAYS = 0x0e000000 } SceGxmStencilFunc;
typedef enum { SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_ZERO, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_LAST = 7 } SceGxmStencilOp;
typedef enum { SCE_GXM_REGION_CLIP_OUTSIDE = 1 } SceGxmRegionClipMode;
typedef struct { uint32_t words[4]; } SceGxmTexture;
typedef struct { unsigned index; } SceGxmProgramParameter;
typedef struct { int uniforms; } SceGxmVertexProgram;
typedef struct { int number; } SceGxmFragmentProgram;

enum { DEPTH_FUNC, DEPTH_WRITE, PROGRAM_MODE, CULL, REF, STENCIL, CLIP = STENCIL + 6, FIXED = CLIP + 4 };
enum { UNSET = 0x7fc0dead };

typedef struct SceGxmContext {
    uint32_t fixed[FIXED];
    const void *vp, *fp, *stream[2], *palette, *reservedFor[2];
    SceGxmTexture texture[2];
    uint32_t vertex[60], fragment[6]; /* the reserved buffers, floats by their bits */
} SceGxmContext;

static SceGxmContext sContext;
static unsigned sCalls;

#define FIXED_CALL(field, value) (sCalls++, c->fixed[field] = (uint32_t)(value))
static void sceGxmSetFrontDepthFunc(SceGxmContext *c, SceGxmDepthFunc v) { FIXED_CALL(DEPTH_FUNC, v); }
static void sceGxmSetFrontDepthWriteEnable(SceGxmContext *c, SceGxmDepthWriteMode v) { FIXED_CALL(DEPTH_WRITE, v); }
static void sceGxmSetFrontFragmentProgramEnable(SceGxmContext *c, SceGxmFragmentProgramMode v) { FIXED_CALL(PROGRAM_MODE, v); }
static void sceGxmSetCullMode(SceGxmContext *c, SceGxmCullMode v) { FIXED_CALL(CULL, v); }
static void sceGxmSetFrontStencilRef(SceGxmContext *c, unsigned v) { FIXED_CALL(REF, v); }
static void sceGxmSetFrontStencilFunc(SceGxmContext *c, SceGxmStencilFunc func, SceGxmStencilOp fail, SceGxmStencilOp depthFail, SceGxmStencilOp pass,
                                      uint8_t compare, uint8_t write)
{
    const uint32_t v[6] = {func, fail, depthFail, pass, compare, write};
    memcpy(&c->fixed[STENCIL], v, sizeof v);
    sCalls++;
}
static void sceGxmSetRegionClip(SceGxmContext *c, SceGxmRegionClipMode mode, unsigned x0, unsigned y0, unsigned x1, unsigned y1)
{
    const uint32_t v[4] = {x0, y0, x1, y1};
    (void)mode;
    memcpy(&c->fixed[CLIP], v, sizeof v);
    sCalls++;
}
static void sceGxmSetVertexProgram(SceGxmContext *c, const SceGxmVertexProgram *p) { c->vp = p, sCalls++; }
static void sceGxmSetFragmentProgram(SceGxmContext *c, const SceGxmFragmentProgram *p) { c->fp = p, sCalls++; }
static void sceGxmSetVertexStream(SceGxmContext *c, unsigned k, const void *data) { c->stream[k] = data, sCalls++; }
static void sceGxmSetVertexUniformBuffer(SceGxmContext *c, unsigned k, const void *data) { (void)k, c->palette = data, sCalls++; }
static void sceGxmSetFragmentTexture(SceGxmContext *c, unsigned unit, const SceGxmTexture *t) { c->texture[unit] = *t, sCalls++; }

static void reserve(uint32_t *buffer, unsigned words, void **out)
{
    for (unsigned i = 0; i < words; i++) buffer[i] = UNSET;
    *out = buffer;
    sCalls++;
}
static void sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext *c, void **out) { c->reservedFor[0] = c->vp, reserve(c->vertex, 60, out); }
static void sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext *c, void **out) { c->reservedFor[1] = c->fp, reserve(c->fragment, 6, out); }
static void sceGxmSetUniformDataF(void *buffer, const SceGxmProgramParameter *p, unsigned offset, unsigned count, const float *data)
{
    memcpy((uint32_t *)buffer + p->index + offset, data, count * sizeof *data);
    sCalls++;
}

#include "../../../src/render/gxm/state.h"

#define CHECK(ok, what) do { if (!(ok)) { printf("scene %u, draw %u: %s\n", sScene, sDraw, what); exit(1); } } while (0)

enum { SCENES = 4000, DRAWS = 60 };
static unsigned sScene, sDraw;
static const SceGxmProgramParameter kU = {0}, kFog = {0}, kTest = {4}, kFix = {5};
static const SceGxmVertexProgram kVertex[4] = {{0}, {1}, {1}, {0}};
static const SceGxmFragmentProgram kFragment[8] = {{0}, {1}, {2}, {3}, {4}, {5}, {6}, {7}}; /* its bits: the uniforms it has */
static GxmFragmentParameters sParameters[8];
static const char kMemory[4];

static unsigned below(unsigned n)
{
    static uint32_t x = 2463534242u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return x % n;
}

/* What the next draw is to see: the model of the setters. */
static struct {
    uint32_t fixed[FIXED];
    unsigned vp, fp;
    const void *stream[2], *palette;
    SceGxmTexture texture[2];
    float vertex[60], fragment[6];
} sSeen;

static void want_fixed(GxmState *s, unsigned which)
{
    static const uint32_t ops[4] = {SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_ZERO, SCE_GXM_STENCIL_OP_REPLACE, SCE_GXM_STENCIL_OP_LAST};
    uint32_t *f = sSeen.fixed;
    switch (which) {
    case 0:
        f[DEPTH_FUNC] = below(2) ? SCE_GXM_DEPTH_FUNC_ALWAYS : SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
        f[DEPTH_WRITE] = below(2) ? SCE_GXM_DEPTH_WRITE_DISABLED : SCE_GXM_DEPTH_WRITE_ENABLED;
        gxm_want_raster(s, GXM_RASTER_DEPTH_FUNC | GXM_RASTER_DEPTH_WRITE, f[DEPTH_FUNC] | f[DEPTH_WRITE]);
        return;
    case 1: gxm_want_raster(s, GXM_RASTER_PROGRAM, f[PROGRAM_MODE] = below(2) ? SCE_GXM_FRAGMENT_PROGRAM_DISABLED : SCE_GXM_FRAGMENT_PROGRAM_ENABLED); return;
    case 2: gxm_want_raster(s, GXM_RASTER_CULL, f[CULL] = below(3)); return;
    case 3: gxm_want_raster(s, GXM_RASTER_REF, (f[REF] = below(2) ? below(256) : below(2) * 255u) << 8); return;
    case 4: {
        uint32_t *v = &f[STENCIL];
        const unsigned part = below(6);
        v[part] = part == 0 ? (below(2) ? SCE_GXM_STENCIL_FUNC_EQUAL : SCE_GXM_STENCIL_FUNC_ALWAYS) : part < 4 ? ops[below(4)] : below(256);
        gxm_want_stencil(s, (SceGxmStencilFunc)v[0], (SceGxmStencilOp)v[1], (SceGxmStencilOp)v[2], (SceGxmStencilOp)v[3], (uint8_t)v[4], (uint8_t)v[5]);
        return;
    }
    default: {
        uint32_t *v = &f[CLIP];
        v[below(4)] = below(960);
        gxm_want_clip(s, v[0], v[1], v[2], v[3]);
    }
    }
}

static void want_some(GxmState *s)
{
    const unsigned which = below(12);
    if (which < 6) want_fixed(s, which);
    else if (which == 6) s->want.vp = &kVertex[sSeen.vp = below(4)];
    else if (which == 7) s->want.fp = &kFragment[sSeen.fp = below(8)];
    else if (which == 8) {
        const unsigned k = below(2);
        s->want.stream[k] = sSeen.stream[k] = &kMemory[below(4)];
    } else if (which == 9) {
        const unsigned unit = below(2);
        sSeen.texture[unit].words[below(4)] = below(3);
        gxm_want_texture(s, unit, &sSeen.texture[unit]);
    } else if (which == 10) sSeen.vertex[below(60)] = (float)below(3);
    else sSeen.fragment[below(6)] = (float)below(3);
}

static void draw(GxmState *s, float u[60])
{
    const SceGxmContext *c = &sContext;
    if (kVertex[sSeen.vp].uniforms) {
        if (below(3) == 0) sSeen.palette = &kMemory[below(4)];
        s->want.palette = sSeen.palette;
        s->vertexParameter = &kU;
        s->want.u = memcpy(u, sSeen.vertex, sizeof sSeen.vertex);
    }
    if (sSeen.fp != 0) {
        s->fragmentParameters = &sParameters[sSeen.fp];
        memcpy(s->want.fragment, sSeen.fragment, sizeof sSeen.fragment);
    }
    const unsigned before = sCalls, said = gxm_state_apply(s, &sContext);
    CHECK(said == sCalls - before, "the calls made are not the calls returned");
    CHECK(memcmp(c->fixed, sSeen.fixed, sizeof c->fixed) == 0, "depth, cull, stencil or clip state");
    CHECK(c->vp == &kVertex[sSeen.vp] && c->fp == &kFragment[sSeen.fp], "the programs");
    CHECK(memcmp(c->stream, sSeen.stream, sizeof c->stream) == 0, "the streams");
    CHECK(memcmp(c->texture, sSeen.texture, sizeof c->texture) == 0, "the textures");
    if (kVertex[sSeen.vp].uniforms) {
        CHECK(c->reservedFor[0] == c->vp, "a vertex uniform buffer of another program");
        CHECK(memcmp(c->vertex, sSeen.vertex, sizeof c->vertex) == 0, "the vertex uniforms");
        CHECK(c->palette == sSeen.palette, "the palette");
    }
    if (sSeen.fp != 0) CHECK(c->reservedFor[1] == c->fp, "a fragment uniform buffer of another program");
    if (sSeen.fp & 1u) CHECK(memcmp(c->fragment, sSeen.fragment, 4 * sizeof(float)) == 0, "the fog colour");
    if (sSeen.fp & 2u) CHECK(memcmp(&c->fragment[4], &sSeen.fragment[4], sizeof(float)) == 0, "the test");
    if (sSeen.fp & 4u) CHECK(memcmp(&c->fragment[5], &sSeen.fragment[5], sizeof(float)) == 0, "the factor");
}

int main(void)
{
    static float u[2 * DRAWS][60];
    static GxmState s;
    for (unsigned f = 0; f < 8; f++) sParameters[f] = (GxmFragmentParameters){f & 1u ? &kFog : NULL, f & 2u ? &kTest : NULL, f & 4u ? &kFix : NULL};
    for (sScene = 0; sScene < SCENES; sScene++) {
        memset(&sContext, 0xee, sizeof sContext);
        const unsigned before = sCalls, said = gxm_state_begin(&s, &sContext, 960, 544);
        CHECK(said == sCalls - before, "the calls the scene's start made are not the calls returned");
        static const uint32_t start[FIXED] = {SCE_GXM_DEPTH_FUNC_ALWAYS, SCE_GXM_DEPTH_WRITE_DISABLED, 0, 0, 0, SCE_GXM_STENCIL_FUNC_ALWAYS, 0, 0, 0, 255, 255,
                                              0, 0, 959, 543};
        CHECK(memcmp(sContext.fixed, start, sizeof start) == 0, "the scene's first state");
        memcpy(sSeen.fixed, start, sizeof start);
        sSeen.palette = &kMemory[below(4)];
        s.want.vp = &kVertex[sSeen.vp = below(4)];
        s.want.fp = &kFragment[sSeen.fp = below(8)];
        for (unsigned k = 0; k < 2; k++) {
            s.want.stream[k] = sSeen.stream[k] = &kMemory[below(4)];
            sSeen.texture[k].words[0] = 1u + below(3);
            gxm_want_texture(&s, k, &sSeen.texture[k]);
        }
        for (sDraw = 0; sDraw < DRAWS; sDraw++) {
            for (unsigned n = below(5); n > 0; n--) want_some(&s);
            draw(&s, u[2 * sDraw]);
            if (below(4) != 0) continue;
            /* The same again, a state wanted and wanted back in between, from uniforms elsewhere in memory: nothing to send. */
            const uint32_t raster = s.want.raster;
            const void *palette = sSeen.palette;
            gxm_want_raster(&s, ~0u, ~raster);
            gxm_want_raster(&s, ~0u, raster);
            const unsigned sent = sCalls;
            draw(&s, u[2 * sDraw + 1]);
            CHECK(sCalls - sent == (palette != sSeen.palette), "calls for a draw like the one before");
        }
    }
    printf("gxm_state: %u scenes, %u draws and more, %u calls\n", SCENES, SCENES * DRAWS, sCalls);
    return 0;
}
