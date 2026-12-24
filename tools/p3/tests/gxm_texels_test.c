/* gxm.c's textures over many flips that send and release rasters (gxm_texels_broken.sh builds and runs it): each texture holds what the game
 * sent, for as long as a frame in flight may draw it, at an address GXM takes; a scene's textures cost the kernel no block; and what is
 * released is whole again for the next scene. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/render/gxm/gxm.c"

uint32_t p4pc_flip_count(void) { return 0; }
uint64_t p4_os_now_ns(void) { return 0; }

#define CHECK(ok, ...) do { if (!(ok)) { printf(__VA_ARGS__); putchar('\n'); exit(1); } } while (0)
enum { FLIPS = 400, HELD = 96, SENT_A_FLIP = 6, SCENE = 48, STREAM = 16 * 1024 * 1024 };
typedef struct {
    uint32_t asset, releasedAt; /* the flip that released it; 0: still held */
    int width, height, depth;
    SceGxmTexture texture;
    uint8_t *pixels, palette[256 * 4];
} Sent;
static Sent sSent[HELD];
static unsigned sHeld;
static uint32_t sFlip, sAssets, sSeed = 1;
static uint8_t sStream[STREAM] __attribute__((aligned(16)));
static size_t sStreamSize;

static uint32_t any(uint32_t below)
{
    sSeed = sSeed * 1664525u + 1013904223u;
    return (sSeed >> 8) % below;
}

static void record(uint32_t tag, const void *head, size_t headSize, size_t bodySize)
{
    const P4PktChunk chunk = {tag, (uint32_t)(headSize + bodySize)};
    CHECK(sStreamSize + sizeof chunk + chunk.size <= STREAM, "stream full");
    memcpy(sStream + sStreamSize, &chunk, sizeof chunk);
    memcpy(sStream + sStreamSize + sizeof chunk, head, headSize);
    sStreamSize += sizeof chunk + chunk.size;
}

static void begin(void)
{
    const P4PktFile file = {P4PKT_MAGIC, P4PKT_VERSION, ++sFlip, 640, 448};
    const P4PktFrameBegin frame = {.alpha1 = 0x44u};
    sStreamSize = 0;
    record(P4PKT_FILE, &file, sizeof file, 0);
    record(P4PKT_FRAME_BEGIN, &frame, sizeof frame, 0);
}

static size_t pixel_bytes(const Sent *s) { return (size_t)s->width * (size_t)s->depth / 8u * (size_t)s->height; }

static void send(int width, int height, int depth)
{
    CHECK(sHeld < HELD, "no room for a raster");
    Sent *s = &sSent[sHeld++];
    *s = (Sent){.asset = sAssets++, .width = width, .height = height, .depth = depth};
    const size_t bytes = pixel_bytes(s), palette = depth == 8 ? 1024 : depth == 4 ? 64 : 0;
    const P4PktRaster r = {.guest = 0x100u + s->asset * 16u, .width = width, .height = height, .depth = depth, .stride = width * depth / 8, .type = 4,
                           .format = depth == 8 ? 0x25u : depth == 4 ? 0x45u : 1u, .pixelBytes = (uint32_t)bytes, .paletteBytes = (uint32_t)palette};
    record(P4PKT_RASTER, &r, sizeof r, bytes + palette);
    uint8_t *body = sStream + sStreamSize - bytes - palette;
    for (size_t k = 0; k < bytes + palette; k++) body[k] = (uint8_t)any(256);
    s->pixels = malloc(bytes);
    memcpy(s->pixels, body, bytes);
    if (palette != 0) gxm_palette(body + bytes, depth, s->palette);
}

static void release(Sent *s)
{
    const P4PktRelease gone = {s->asset};
    record(P4PKT_RELEASE, &gone, sizeof gone, 0);
    s->releasedAt = sFlip;
}

static void check(Sent *s)
{
    if (s->releasedAt == 0) {
        const int slot = asset_slot(s->asset);
        CHECK(slot >= 0 && sHasTexture[slot], "flip %u: no texture for raster %u", sFlip, s->asset);
        s->texture = sTexture[slot];
    }
    const uint8_t *texels = sceGxmTextureGetData(&s->texture), *palette = sceGxmTextureGetPalette(&s->texture);
    CHECK(pool_holds(&sTexelPool, texels, 1) == (s->width % 16 == 0), "flip %u: a texture %d wide in the wrong memory", sFlip, s->width);
    CHECK(memcmp(texels, s->pixels, pixel_bytes(s)) == 0, "flip %u: raster %u: other texels than were sent", sFlip, s->asset);
    if (s->depth == 16) return;
    CHECK((uintptr_t)palette == (uintptr_t)texels - 1024u, "flip %u: raster %u: its palette is not where GXM looks", sFlip, s->asset);
    CHECK(memcmp(palette, s->palette, s->depth == 8 ? 1024 : 64) == 0, "flip %u: raster %u: another palette than was sent", sFlip, s->asset);
}

/* A raster released by this flip's stream may still be drawn by the frame before, so it is checked once more; then it is forgotten. */
static void end(void)
{
    const P4PktPresent present = {sFlip};
    record(P4PKT_PRESENT, &present, sizeof present, 0);
    p3gxm_live_frame(sStream, sStreamSize, sFlip);
    unsigned kept = 0;
    for (unsigned k = 0; k < sHeld; k++) {
        check(&sSent[k]);
        if (sSent[k].releasedAt == 0) sSent[kept++] = sSent[k];
        else free(sSent[k].pixels);
    }
    sHeld = kept;
}

static void release_all(void)
{
    begin();
    for (unsigned k = 0; k < sHeld; k++) release(&sSent[k]);
    end();
    for (int k = 0; k < CONTEXTS; k++) begin(), end();
    for (int b = 0; b < sTexelPool.count; b++) {
        const Span *all = sTexelPool.block[b].free;
        CHECK(all != NULL && all->next == NULL && all->size + 2u * SPAN_ALIGN > sTexelPool.block[b].size, "block %d is in pieces with every raster released", b);
    }
}

int main(void)
{
    static const int depths[] = {8, 4, 16};
    p3gxm_live_open(0, 0, 0);
    begin(), end();
    const size_t blocks = sMemory.gpuBlocks;

    begin();
    for (int k = 0; k < SCENE; k++) send(16 << any(4), 128, depths[any(3)]);
    end();
    CHECK(sFirst.count[FIRST_MEMBLOCK] == 0, "a scene's %d textures took %u memory blocks", SCENE, sFirst.count[FIRST_MEMBLOCK]);
    release_all();

    for (int flip = 0; flip < FLIPS; flip++) {
        begin();
        for (unsigned k = 0; k < sHeld; k++)
            if (any(sHeld < HELD / 2 ? 16 : 6) == 0) release(&sSent[k]);
        for (int k = 0; k < SENT_A_FLIP && sHeld < HELD; k++) send(any(8) == 0 ? 24 : 16 << any(5), 1 + (int)any(300), depths[any(3)]);
        end();
    }
    release_all();
    CHECK(sMemory.gpuBlocks == blocks, "%u bytes of blocks kept with every raster released", (unsigned)(sMemory.gpuBlocks - blocks));

    /* textures larger than a block, the first of just a block's size with its span's header */
    begin();
    for (int k = 0; k < 9; k++) send(832, 1259, 8);
    end();
    begin(), send(1024, 1500, 8), end();
    release_all();
    printf("%u rasters over %u flips hold what was sent, in %d blocks\n", sAssets, sFlip, sTexelPool.count);
    return 0;
}
