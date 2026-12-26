/* gxm.c's mesh draws that read or keep the frame's alpha (gxm_meshalpha_broken.sh builds and runs it), through the live path: a flat quad over the
 * whole screen, with what sceGxmDraw is asked for run on one pixel and compared with the GS's.
 * An alpha test that fails whole with ZB_ONLY draws depth and neither colour nor alpha.
 * A run of shadows (DATE) tests each fragment's alpha: one that fails leaves its pixel open to the next.
 * An environment pass with ALPHA 0x58 (Cs * Ad + Cd) adds its map by the alpha its base left, and a mask drawn before it is kept where it reads.
 * An environment pass draws its map in its base's vertex colour, prelit plus lights, by the vertex program the draw is given. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/gxm.h>
static int seen_draw(SceGxmContext *c, SceGxmPrimitiveType primitive, SceGxmIndexFormat format, const void *indices, unsigned count);
#define sceGxmDraw seen_draw
#include "../../../src/render/gxm/gxm.c"
#undef sceGxmDraw

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

#define CHECK(ok, ...) do { if (!(ok)) { printf(__VA_ARGS__); putchar('\n'); exit(1); } } while (0)
enum { STREAM = 65536, QUAD = 1, PRELIT_QUAD, LIT_QUAD, PRELIT_LIT_QUAD, TEXTURES }; /* assets: the presented frame, the quads, then kTexels */
enum { PRELIT_RED = 40 }; /* of the quads with a prelit colour */
static const uint8_t kTexels[][2] = {{128, 128}, {0, 128}, {128, 4}, {12, 40}, {4, 6}}; /* each texture's alphas, left and right (GS, 0x80 is 1) */
enum { TEXTURE_COUNT = sizeof kTexels / sizeof *kTexels };
static uint8_t sStream[STREAM] __attribute__((aligned(16)));
static size_t sStreamSize;

/* The pixel: its colour (red), alpha and stencil, and the half of each texture it samples. */
static struct { float colour, alpha; unsigned stencil, depths; } sPixel;
static int sHalf;

static float stored(float x) { return floorf(gxm_minf(gxm_maxf(x, 0.0f), 1.0f) * 255.0f + 0.5f) / 255.0f; }

static int stencil_passes(uint32_t stencil, unsigned ref)
{
    const uint32_t func = stencil & 0x0e000000u;
    return func == (uint32_t)SCE_GXM_STENCIL_FUNC_ALWAYS || (func == (uint32_t)SCE_GXM_STENCIL_FUNC_EQUAL && sPixel.stencil == ref);
}

static void stencil_op(uint32_t stencil, unsigned ref)
{
    const uint32_t op = stencil >> 6 & 7u;
    if (op == (uint32_t)SCE_GXM_STENCIL_OP_ZERO) sPixel.stencil = 0;
    else if (op == (uint32_t)SCE_GXM_STENCIL_OP_REPLACE) sPixel.stencil = ref;
    else CHECK(op == (uint32_t)SCE_GXM_STENCIL_OP_KEEP, "stencil op %u", (unsigned)op);
}

/* The red the bound vertex program gives the draw d, whose vertices are all alike, by what its source says of the colour. */
static float vertex_red(const Draw *d)
{
    unsigned s = 0;
    while (s < MESH_PROGRAMS && (sMeshPrograms[s].vp == NULL || sMeshPrograms[s].vp != sState.want.vp)) s++;
    CHECK(s < MESH_PROGRAMS, "a mesh drawn by no mesh program");
    const char *source = mesh_program_source(s);
    const MeshVertex *v = d->vertices;
    float red = (float)v->col[0] / 255.0f;
    if (strstr(source, "c.rgb = min(prelit.rgb + l, ") != NULL) {
        red += d->u[16];
        for (int l = 0; l < 2; l++) {
            const float *at = &d->u[20 + l * 8];
            red += d->u[24 + l * 8] * gxm_maxf(-(at[0] * v->nrm[0] + at[1] * v->nrm[1] + at[2] * v->nrm[2]), 0.0f);
        }
        red = gxm_minf(red, 1.0f);
    }
    if (strstr(source, "oCol = u[9];") != NULL) return d->u[36];
    CHECK(strstr(source, "oCol = c * u[9];") != NULL || strstr(source, "oCol = float4(c.rgb * u[9].rgb, u[9].a);") != NULL, "a vertex colour of another form");
    return red * d->u[36];
}

/* One fragment of the mesh draw d by its program `half`, white texels, black or lit by the vertex colour. */
static void mesh_fragment(const Draw *d, int half, uint32_t stencil, unsigned ref)
{
    if (!stencil_passes(stencil, ref)) return;
    const float cs = vertex_red(d), as = (d->u[59] > 0.0f ? 1.0f : (float)kTexels[d->cutTexture - TEXTURES][sHalf] * 2.0f / 255.0f) * d->u[39], ad = sPixel.alpha;
    const unsigned test = d->variant[half] >> FP_TEST_SHIFT;
    if (test == TEST_KEEP_PASSING && as < d->alphaThreshold) return;
    if (test == TEST_KEEP_FAILING && as > nextafterf(d->alphaThreshold, -INFINITY)) return;
    stencil_op(stencil, ref);
    const uint8_t mask = half == 1 && d->failRgbOnly ? d->mask & (uint8_t)~SCE_GXM_COLOR_MASK_A : d->mask;
    CHECK(d->blend == 0 || d->blend == 1 || d->blend == 3 || d->blend == 7, "blend %u", d->blend);
    const float cd = sPixel.colour, out = d->blend == 0 ? cs : d->blend == 1 ? cs * as + cd * (1.0f - as) : d->blend == 3 ? cs + cd : cs * ad + cd;
    if (mask & SCE_GXM_COLOR_MASK_R) sPixel.colour = stored(out);
    if (mask & SCE_GXM_COLOR_MASK_A) sPixel.alpha = stored(as);
}

static int seen_draw(SceGxmContext *c, SceGxmPrimitiveType primitive, SceGxmIndexFormat format, const void *indices, unsigned count)
{
    (void)c, (void)primitive, (void)format, (void)indices, (void)count;
    const GxmStateValues *s = &sState.want;
    const unsigned ref = (s->raster & GXM_RASTER_REF) >> 8;
    if (s->fp == sSeedFp || (s->raster & GXM_RASTER_PROGRAM) == (uint32_t)SCE_GXM_FRAGMENT_PROGRAM_DISABLED) {
        if (s->stream[0] == sMeshVertices[QUAD]) sPixel.depths += (s->raster & GXM_RASTER_DEPTH_WRITE) == (uint32_t)SCE_GXM_DEPTH_WRITE_ENABLED;
        if (s->fp != sSeedFp || sPixel.alpha == 1.0f) stencil_op(s->stencil, ref);
        return 0;
    }
    /* Draws alike in all of these ask for the same pixels, so the first will do. */
    for (unsigned i = 0; i < sDrawCount; i++) {
        const Draw *d = &sDraws[i];
        if (d->kind != MESH || wholly_unseen(d) || s->stream[0] != d->vertices || memcmp(sState.have.u, d->u, sizeof d->u) != 0) continue;
        if (memcmp(&sState.texture[sTexUnit], &d->texture, sizeof d->texture) != 0 || (s->fp != d->fp[0] && s->fp != d->fp[1])) continue;
        if (d->date && d->testMode != ALPHA_TEST_OFF && s->fragment[4] != d->alphaThreshold) continue;
        mesh_fragment(d, s->fp != d->fp[0], s->stencil, ref);
        return 0;
    }
    CHECK(s->stream[0] != sMeshVertices[QUAD], "a mesh drawn as none of the frame's");
    return 0;
}

static void *chunk(uint32_t tag, size_t size)
{
    CHECK(sStreamSize + sizeof(P4PktChunk) + size <= STREAM, "stream full");
    *(P4PktChunk *)(sStream + sStreamSize) = (P4PktChunk){tag, (uint32_t)size};
    void *body = memset(sStream + sStreamSize + sizeof(P4PktChunk), 0, size);
    sStreamSize += sizeof(P4PktChunk) + size;
    return body;
}

/* 16 x 8 white texels by a palette, whose alphas the renderer knows: the left half of alpha `left`, the right half of `right` (GS, 0x80 is 1). */
static void texture(uint8_t left, uint8_t right)
{
    P4PktRaster *r = chunk(P4PKT_RASTER, sizeof *r + 128 + 1024);
    *r = (P4PktRaster){.guest = 0x20000u + left * 256u + right, .width = 16, .height = 8, .depth = 8, .stride = 16, .type = 4, .format = 0x25, .pixelBytes = 128,
                       .paletteBytes = 1024};
    uint8_t *t = (uint8_t *)(r + 1);
    for (int i = 0; i < 128; i++) t[i] = i % 16 >= 8;
    for (int i = 0; i < 256; i++) memcpy(t + 128 + i * 4, (const uint8_t[4]){255, 255, 255, i == 0 ? left : right}, 4);
}

/* The quad over the whole screen, facing the camera, with the lights and the prelit colour `kind` names. */
static void quad(int kind)
{
    const int lit = kind == LIT_QUAD || kind == PRELIT_LIT_QUAD, prelit = kind == PRELIT_QUAD || kind == PRELIT_LIT_QUAD;
    P4PktGeometry *g = chunk(P4PKT_GEOMETRY, sizeof *g + 80 + (lit ? 48 : 0) + (prelit ? 16 : 0) + 16);
    *g = (P4PktGeometry){.vertexCount = 4, .triangleCount = 2, .materialCount = 1, .flags = lit ? 0x30u : 0u, .positionBytes = 48, .uvBytes = 32,
                         .normalBytes = lit ? 48 : 0, .prelitBytes = prelit ? 16 : 0, .triangleBytes = 16, .digest = {(uint8_t)kind}};
    float *f = (float *)(g + 1);
    for (int k = 0; k < 4; k++, f += 3) f[0] = k & 1 ? 11.0f : -11.0f, f[1] = k & 2 ? 11.0f : -11.0f, f[2] = 10.0f;
    for (int k = 0; k < 4 && lit; k++, f += 3) f[2] = -1.0f;
    for (int k = 0; k < 4; k++, f += 2) f[0] = (float)(k & 1), f[1] = (float)(k >> 1);
    for (int k = 0; k < 4 && prelit; k++, f++) memcpy(f, (const uint8_t[4]){PRELIT_RED, 90, 160, 255}, 4);
    memcpy(f, (const uint16_t[8]){0, 1, 2, 0, 2, 1, 3, 0}, 16);
}

static void begin(int first)
{
    static uint32_t flip;
    sStreamSize = 0;
    *(P4PktFile *)chunk(P4PKT_FILE, sizeof(P4PktFile)) = (P4PktFile){P4PKT_MAGIC, P4PKT_VERSION, flip++, 640, 448};
    *(P4PktFrameBegin *)chunk(P4PKT_FRAME_BEGIN, sizeof(P4PktFrameBegin)) = (P4PktFrameBegin){.alpha1 = 0x44u};
    if (first) {
        *(P4PktRaster *)chunk(P4PKT_RASTER, sizeof(P4PktRaster)) =
            (P4PktRaster){.guest = 0x100, .width = 640, .height = 448, .depth = 32, .stride = 2560, .type = 2, .format = 5};
        for (int k = QUAD; k < TEXTURES; k++) quad(k);
        for (int k = 0; k < TEXTURE_COUNT; k++) texture(kTexels[k][0], kTexels[k][1]);
    }
    *(P4PktTarget *)chunk(P4PKT_TARGET_BEGIN, sizeof(P4PktTarget)) = (P4PktTarget){P4PKT_NONE, 0};
    P4PktCamera *c = chunk(P4PKT_CAMERA, sizeof *c);
    *c = (P4PktCamera){.projection = 1, .viewWindow = {1.0f, 1.0f}, .nearPlane = 1.0f, .farPlane = 100.0f, .fogPlane = 50.0f};
    c->frameLtm[0] = c->frameLtm[5] = c->frameLtm[10] = 1.0f;
}

static void end(float colour, float alpha)
{
    *(P4PktTarget *)chunk(P4PKT_TARGET_END, sizeof(P4PktTarget)) = (P4PktTarget){P4PKT_NONE, 0};
    chunk(P4PKT_PRESENT, sizeof(P4PktPresent));
    sPixel.colour = colour, sPixel.alpha = alpha, sPixel.stencil = 0, sPixel.depths = 0;
    static uint32_t flip;
    p3gxm_live_frame(sStream, sStreamSize, flip++);
}

/* The quad in a material colour and GS state; envAlpha: an environment pass by that ALPHA, its map white. */
static void mesh_of(uint32_t geometry, uint32_t colour, uint32_t test1, int zWrite, uint32_t cutout, uint32_t envAlpha)
{
    if (envAlpha != 0) {
        P4PktMaterial *m = chunk(P4PKT_MATERIAL, sizeof *m);
        *m = (P4PktMaterial){.colour = colour, .surface = {1, 1, 1}, .effects = 2, .uv = {{1, 0}, {0, 1}, {0, 0}}, .dualTexture = P4PKT_NONE,
                             .envTexture = TEXTURES, .envCoefficient = 0.5f, .envAlpha = envAlpha, .envFix = envAlpha == 0x68u ? 0x80u : 0u};
    }
    P4PktDrawMesh *d = chunk(P4PKT_DRAW_MESH, sizeof *d);
    *d = (P4PktDrawMesh){.state = {.zTest = 1, .zWrite = (uint8_t)zWrite, .cull = 1, .vertexAlpha = 1, .date = test1 >> 14 & 1u, .alpha1 = 0x44u, .test1 = test1,
                                   .texture = TEXTURES + cutout, .filter = 2, .addressU = 1, .addressV = 1, .materialColour = colour},
                         .geometry = geometry, .indexCount = 6};
    d->world[0] = d->world[5] = d->world[10] = 1.0f;
}

static void mesh(uint32_t colour, uint32_t test1, int zWrite, uint32_t cutout, uint32_t envAlpha)
{
    mesh_of(QUAD, colour, test1, zWrite, cutout, envAlpha);
}

/* Alpha alone, over the whole screen. */
static void mask(void)
{
    P4PktDrawIm *im = chunk(P4PKT_DRAW_IM2D, sizeof *im + 4 * 64);
    *im = (P4PktDrawIm){.state = {.zTest = 1, .cull = 1, .vertexAlpha = 1, .alpha1 = 0x44u, .test1 = 0x1001u, .frameMask = 0x00ffffffu, .texture = P4PKT_NONE,
                                  .materialColour = 0xffffffffu},
                        .primitive = 5, .vertexCount = 4, .vertexSize = 64};
    for (int k = 0; k < 4; k++)
        memcpy((float *)(im + 1) + k * 16, (const float[12]){(k & 1) * 640.0f, (k >> 1) * 448.0f, 65535.0f, 0, 0, 0, 1, 0, 255, 255, 255, 255}, 48);
}

static const Draw *drawn(uint8_t kind, uint8_t blend, uint8_t mask)
{
    for (unsigned i = 0; i < sDrawCount; i++)
        if (sDraws[i].kind == kind && sDraws[i].blend == blend && sDraws[i].mask == mask && !wholly_unseen(&sDraws[i])) return &sDraws[i];
    return NULL;
}

/* A grey model of material alpha `alpha` with its map added by the alpha it left: base, then env x 0.5 x Ad. */
static void environment(uint32_t envAlpha, uint32_t alpha)
{
    begin(0);
    mask();
    mesh(alpha << 24 | 0x808080u, 0x1003u, 1, 0, envAlpha);
    sHalf = 0;
    end(0.25f, 1.0f);
    const float a = (float)alpha / 255.0f, base = stored(128.0f / 255.0f * a + 0.25f * (1.0f - a));
    const float map = 128.0f * 255.0f * 0.00197001174f * 0.5f / 128.0f, want = stored(base + map * (envAlpha == 0x58u ? a : 1.0f));
    CHECK(fabsf(sPixel.colour - want) < 1.5f / 255.0f, "ALPHA 0x%x over alpha %u: %.1f, the GS %.1f", (unsigned)envAlpha, (unsigned)alpha,
          sPixel.colour * 255.0f, want * 255.0f);
    const Draw *before = drawn(IM2D, 0, SCE_GXM_COLOR_MASK_A);
    CHECK(before != NULL && before->alphaAlone, "no mask");
    CHECK((before->alphaReads != 0) == (envAlpha == 0x58u), "ALPHA 0x%x: the mask is drawn over %u boxes", (unsigned)envAlpha, (unsigned)before->alphaReads);
    const Draw *env = drawn(MESH, 7, SCE_GXM_COLOR_MASK_ALL);
    if (envAlpha == 0x58u) CHECK(env != NULL && env->box[0] == 0 && env->box[1] == 0 && env->box[2] == WIDTH && env->box[3] == HEIGHT, "not the box it reads");
}

/* A quad of its own colour or lit, and its map by ALPHA 0x68: base, then base's vertex colour x 0.5. Ambient light, and one light along the
 * view that shines on the quad's face. */
static void lit_environment(uint32_t geometry, float ambient, float directional)
{
    begin(0);
    P4PktLights *lights = chunk(P4PKT_LIGHTS, sizeof *lights);
    *lights = (P4PktLights){.ambient = {ambient, ambient, ambient}, .directionalCount = 1, .at = {{0.0f, 0.0f, 1.0f}},
                            .colour = {{directional, directional, directional}}};
    mesh_of(geometry, 0xff808080u, 0x1003u, 1, 0, 0x68u);
    sHalf = 0;
    end(0.0f, 1.0f);
    const float prelit = geometry == LIT_QUAD ? 0.0f : (float)PRELIT_RED / 255.0f;
    const float light = fminf(prelit + (geometry == PRELIT_QUAD ? 0.0f : ambient + directional), 1.0f);
    const float map = 128.0f * 255.0f * 0.00197001174f * 0.5f / 128.0f, want = stored(stored(128.0f / 255.0f * light) + map * light);
    CHECK(fabsf(sPixel.colour - want) < 1.5f / 255.0f, "quad %u in light %.2f: with its map %.1f, the GS %.1f", (unsigned)geometry, light,
          sPixel.colour * 255.0f, want * 255.0f);
}

/* The passes of a black material: none is drawn after a shadow no fragment of which fails its test; one that can fail leaves its alpha to the pass. */
static void black(uint32_t cutout)
{
    begin(0);
    mesh(0x50000000u, 0xc01bu, 0, cutout, 0x58u);
    mesh(0x50000000u, 0xc01bu, 0, 0, 0);
    sHalf = 0;
    end(0.5f, 1.0f);
    const Draw *pass = drawn(MESH, 0, SCE_GXM_COLOR_MASK_A);
    CHECK((pass != NULL) == (cutout != 0), "cutout %u: %s pass", (unsigned)cutout, pass ? "a black" : "no black");
    CHECK(drawn(MESH, 7, SCE_GXM_COLOR_MASK_ALL) == NULL, "a black pass that reads the frame's alpha");
}

/* ATST NEVER with AFAIL ZB_ONLY, then the same with a map to add: the depth, and of the colours the map's alone. */
static void depth_alone(uint32_t envAlpha)
{
    begin(0);
    mesh(0xff808080u, 0x2001u, 1, 1, envAlpha);
    sHalf = 1;
    end(0.25f, 0.5f);
    CHECK(drawn(MESH, 0, SCE_GXM_COLOR_MASK_NONE) != NULL, "a mesh of depth alone that writes more");
    const float map = envAlpha == 0 ? 0.0f : 128.0f * 255.0f * 0.00197001174f * 0.5f / 128.0f;
    CHECK(sPixel.depths == 1, "a mesh of depth alone: %u writes of it with no fragment program", sPixel.depths);
    CHECK(fabsf(sPixel.colour - stored(0.25f + map)) < 1.5f / 255.0f, "a mesh of depth alone: colour %.1f", sPixel.colour * 255.0f);
    CHECK(envAlpha != 0 || sPixel.alpha == 0.5f, "a mesh of depth alone: alpha %.1f", sPixel.alpha * 255.0f);
}

/* A run of shadows of random colour, texture and test over a pixel of alpha `alpha`, by the GS: a pixel whose alpha has bit 7 takes a fragment;
 * one that passes blends and writes its alpha (below 0x80); one that fails does the same with FB_ONLY, blends and leaves the alpha with RGB_ONLY,
 * and does nothing with KEEP. The renderer draws no failing fragment of an RGB_ONLY shadow whose material alone would pass, and
 * leaves out a last shadow of alpha 0, whose alpha nothing reads. */
static void shadows(unsigned *lost)
{
    /* alphatest.h puts its threshold 1/16 of a step below the whole value, and so does the rule here. */
    static const uint32_t tests[] = {0xf08bu, 0xf08bu, 0xc01bu, 0xc80bu, 0xd7fbu, 0xc000u, 0xf07du}; /* GEQUAL but for none and GREATER 7 */
    static const uint32_t alphas[] = {0, 5, 12, 40, 80, 192};
    const float alpha = rand() % 5 == 0 ? 0.25f : 1.0f;
    float colour = 200.0f / 255.0f, left = alpha;
    char said[256] = "";
    sHalf = rand() & 1;
    begin(0);
    for (int n = 1 + rand() % 6; n > 0; n--) {
        const uint32_t test1 = tests[rand() % 7], a = alphas[rand() % 6], red = rand() & 255, k = rand() % TEXTURE_COUNT;
        mesh(a << 24 | red, test1, 0, k, 0);
        snprintf(said + strlen(said), sizeof said - strlen(said), " %x:%u*%u", (unsigned)test1, (unsigned)a, kTexels[k][sHalf]);
        if (left < 1.0f) continue;
        const float here = (float)(kTexels[k][sHalf] * a) / 255.0f, most = (float)(128u * a) / 255.0f, as = here * 2.0f / 255.0f;
        const float least = (float)(test1 >> 4 & 255u) + (float)((test1 >> 1 & 7u) == 6u);
        const int passes = (test1 & 1u) == 0 || here >= least - 1.0f / 16.0f, afail = test1 >> 12 & 3u;
        if (!passes && afail == 0) continue;
        if (!passes && afail == 3 && most >= least) {
            CHECK(as <= 14.01f / 255.0f, "a shadow of alpha %.1f is lost", as * 127.5f);
            ++*lost;
            continue;
        }
        colour = stored((float)red / 255.0f * as + colour * (1.0f - as));
        if (passes || afail != 3) left = stored(as);
    }
    end(200.0f / 255.0f, alpha);
    CHECK(fabsf(sPixel.colour - colour) < 0.5f / 255.0f && (left == 0.0f || fabsf(sPixel.alpha - left) < 0.5f / 255.0f), "shadows%s: colour %.0f alpha %.0f, the GS %.0f %.0f", said,
          sPixel.colour * 255.0f, sPixel.alpha * 255.0f, colour * 255.0f, left * 255.0f);
}

int main(void)
{
    p3gxm_live_open(0, 0, 0);
    begin(1);
    end(0, 0);
    for (uint32_t alpha = 32; alpha < 256; alpha += 37) {
        environment(0x58u, alpha);
        environment(0x68u, alpha);
    }
    lit_environment(PRELIT_QUAD, 1.0f, 1.0f);
    lit_environment(LIT_QUAD, 0.1f, 0.0f);
    lit_environment(LIT_QUAD, 0.1f, 0.2f);
    lit_environment(LIT_QUAD, 0.5f, 0.75f);
    lit_environment(PRELIT_LIT_QUAD, 0.1f, 0.1f);
    depth_alone(0);
    depth_alone(0x68u);
    black(0);
    black(1);
    unsigned lost = 0;
    for (int k = 0; k < 4000; k++) shadows(&lost);
    CHECK(lost > 100, "%u fragments that fail in part", lost);
    puts("gxm mesh alpha: ok");
    return 0;
}
