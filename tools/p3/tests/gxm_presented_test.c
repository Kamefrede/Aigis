/* gxm.c's draws of the display raster, the frame presented last (gxm_presented_broken.sh builds and runs it). A summon's glow in small, flip
 * after flip through the live path: a scene of one colour, then a mask that writes alpha alone and a layer that adds the presented frame by
 * that alpha (GS ALPHA 0x58), or a layer that adds it by its own As (0x48). The picture must gather over the flips as the GS's does, in whole
 * numbers, whatever alpha the finished frame holds: its TEX0 has TCC 0. A mask at a target's end keeps its alpha, which its texture shows. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/gxm.c"

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

#define CHECK(ok, ...) do { if (!(ok)) { printf(__VA_ARGS__); putchar('\n'); exit(1); } } while (0)
enum { FLIPS = 60, FRAME = 0, TARGET = 1, STREAM = 8192 };
static uint8_t sStream[STREAM] __attribute__((aligned(16)));
static size_t sStreamSize;

static void record(uint32_t tag, const void *head, size_t headSize, const void *body, size_t bodySize)
{
    const P4PktChunk chunk = {tag, (uint32_t)(headSize + bodySize)};
    CHECK(sStreamSize + sizeof chunk + chunk.size <= STREAM, "stream full");
    memcpy(sStream + sStreamSize, &chunk, sizeof chunk);
    memcpy(sStream + sStreamSize + sizeof chunk, head, headSize);
    if (bodySize != 0) memcpy(sStream + sStreamSize + sizeof chunk + headSize, body, bodySize);
    sStreamSize += sizeof chunk + chunk.size;
}

static void target(uint32_t tag, uint32_t raster)
{
    const P4PktTarget t = {raster, 0};
    record(tag, &t, sizeof t, NULL, 0);
}

/* A quad over the whole canvas, in one colour of RenderWare bytes (255 is 1.0), its UVs `shift` of a texture off its own pixels. */
static void quad(uint32_t alpha1, uint32_t frameMask, uint32_t texture, float grey, float alpha, float width, float height, float shift)
{
    const P4PktDrawIm im = {.state = {.zTest = 1, .cull = 2, .vertexAlpha = 1, .alpha1 = alpha1, .test1 = 0x1001u, .frameMask = frameMask, .texture = texture,
                                      .filter = 2, .addressU = 3, .addressV = 3, .materialColour = 0xffffffffu},
                            .primitive = 5, .vertexCount = 4, .vertexSize = 64};
    float v[4][16] = {0};
    for (int k = 0; k < 4; k++) {
        const float x = (float)(k & 1), y = (float)(k >> 1);
        const float at[12] = {x * width, y * height, 65535.0f, 0.0f, x + shift, y, 1.0f, 0.0f, grey, grey, grey, alpha};
        memcpy(v[k], at, sizeof at);
    }
    record(P4PKT_DRAW_IM2D, &im, sizeof im, v, sizeof v);
}

static void begin(uint32_t flip)
{
    const P4PktFile file = {P4PKT_MAGIC, P4PKT_VERSION, flip, 640, 448};
    const P4PktFrameBegin frame = {.alpha1 = 0x44u};
    sStreamSize = 0;
    record(P4PKT_FILE, &file, sizeof file, NULL, 0);
    record(P4PKT_FRAME_BEGIN, &frame, sizeof frame, NULL, 0);
    if (flip != 0) return;
    const P4PktRaster presented = {.guest = 0x100, .width = 640, .height = 448, .depth = 32, .stride = 2560, .type = 2, .format = 5};
    const P4PktRaster texture = {.guest = 0x200, .width = 256, .height = 128, .depth = 32, .stride = 1024, .type = 5, .format = 5};
    record(P4PKT_RASTER, &presented, sizeof presented, NULL, 0);
    record(P4PKT_RASTER, &texture, sizeof texture, NULL, 0);
}

static void end(uint32_t flip)
{
    const P4PktPresent present = {flip};
    record(P4PKT_PRESENT, &present, sizeof present, NULL, 0);
    p3gxm_live_frame(sStream, sStreamSize, flip);
}

static const Draw *drawn(uint8_t blend, uint8_t mask)
{
    for (unsigned i = 0; i < sDrawCount; i++)
        if (sDraws[i].kind == IM2D && sDraws[i].blend == blend && sDraws[i].mask == mask) return &sDraws[i];
    return NULL;
}

/* The texel the draw's texture reads: its grey, and its alpha by the format's swizzle. */
static float texel(const Draw *d, float *alpha)
{
    const uint32_t word = *(const uint32_t *)sceGxmTextureGetData(&d->texture);
    *alpha = sceGxmTextureGetFormat(&d->texture) == SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1BGR ? 1.0f : (float)(word >> 24) / 255.0f;
    return (float)(word & 0xffu) / 255.0f;
}

static uint8_t stored(float x) { return (uint8_t)(gxm_minf(gxm_maxf(x, 0.0f), 1.0f) * 255.0f + 0.5f); }

static uint32_t sFlip;

/* The glow over FLIPS flips against the GS: scene + Cs * A >> 7, Cs the presented texel times the vertex colour. */
static void glow(uint32_t alpha1, int scene, int grey, int alpha, float shift)
{
    int gs = 0;
    for (int i = 0; i < LIVE_SURFACES; i++)
        for (int k = 0; k < WIDTH * HEIGHT; k++) sLiveMem[i][k] = 0x13000000u;
    for (int flip = 0; flip < FLIPS; flip++, sFlip++) {
        const uint32_t *presented = sLiveMem[sLiveBuffer];
        begin(sFlip);
        target(P4PKT_TARGET_BEGIN, P4PKT_NONE);
        quad(0, 0, P4PKT_NONE, (float)scene, 255.0f, 640.0f, 448.0f, 0.0f);
        if (alpha1 == 0x58u) quad(0x44u, 0x00ffffffu, P4PKT_NONE, 255.0f, (float)alpha, 640.0f, 448.0f, 0.0f);
        quad(alpha1, 0, FRAME, (float)grey, alpha1 == 0x58u ? 128.0f : (float)alpha, 640.0f, 448.0f, shift);
        target(P4PKT_TARGET_END, P4PKT_NONE);
        end(sFlip);

        const Draw *layer = drawn(alpha1 == 0x58u ? 7 : 2, SCE_GXM_COLOR_MASK_ALL);
        CHECK(layer != NULL, "ALPHA 0x%x, flip %d: no layer adds the frame", (unsigned)alpha1, flip);
        CHECK(sceGxmTextureGetData(&layer->texture) == presented, "ALPHA 0x%x, flip %d: not the frame presented last", (unsigned)alpha1, flip);
        CHECK(alpha1 != 0x58u || layer->fused == FUSED_LAYER, "flip %d: the mask and its layer are two draws, for an alpha nobody reads", flip);
        float texelAlpha;
        const float cs = texel(layer, &texelAlpha) * (float)grey / 255.0f;
        const float a = alpha1 == 0x58u ? (float)alpha / 255.0f : texelAlpha * (float)alpha / 255.0f;
        const uint32_t shown = stored((float)scene / 255.0f + cs * a);
        gs = scene + ((gs * grey / 255) * (alpha * 128 / 255) >> 7);
        gs = gs > 255 ? 255 : gs;
        for (int k = 0; k < WIDTH * HEIGHT; k++) sLiveMem[sLiveBuffer][k] = 0x13000000u | shown * 0x010101u;
        /* each flip's whole numbers fall short by up to 3 levels, and the glow keeps its share of the last flip's */
        const float room = 3.0f / (1.0f - (float)grey * (float)alpha / 65025.0f) + 1.0f;
        CHECK((float)abs((int)shown - gs) <= room, "ALPHA 0x%x, flip %d: %u, the GS %d", (unsigned)alpha1, flip, (unsigned)shown, gs);
    }
    CHECK(gs > scene * 5 / 4, "ALPHA 0x%x: no glow to test (%d over %d)", (unsigned)alpha1, gs, scene);
}

static void target_keeps_its_alpha(void)
{
    begin(sFlip);
    target(P4PKT_TARGET_BEGIN, TARGET);
    quad(0x44u, 0x00ffffffu, P4PKT_NONE, 255.0f, 90.0f, 256.0f, 128.0f, 0.0f);
    target(P4PKT_TARGET_END, TARGET);
    end(sFlip++);
    const Draw *mask = drawn(0, SCE_GXM_COLOR_MASK_A);
    CHECK(mask != NULL && mask->pass != 0, "no mask on the target");
    CHECK(!mask->alphaAlone || mask->alphaReads != 0, "a target's alpha, which its texture shows, is left out");
}

int main(void)
{
    p3gxm_live_open(0, 0, 0);
    glow(0x58u, 60, 254, 160, 0.0f);
    glow(0x58u, 90, 200, 100, 0.0f);
    glow(0x58u, 60, 254, 160, 0.01f);
    glow(0x48u, 60, 255, 150, 0.0f);
    glow(0x48u, 40, 230, 200, 0.01f);
    target_keeps_its_alpha();
    puts("the glow gathers over the flips as the GS's");
    return 0;
}
