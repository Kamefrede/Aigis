/* The renderer's front half: turns RW's draws into packets (p4pkt.h). Plain C, no graphics API: it reads the RW render state the
 * device tracks (p4gl_state.c's getters) and guest memory, so the Vita driver links it unchanged. */
#include "p4pkt.h"
#include "../p4gl_rigidlight.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/content_digest.h"
#include "p4pc/guest.h"
#include "p4pc/platform.h"
#include "../p4gl.h"
#include "../p4rw_raster.h"

#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#endif

#define MAX_ASSETS 4096
#define KEY_SLOTS 8192 /* a power of two, twice MAX_ASSETS: the open-addressed table stays at most half full */

typedef struct { uint8_t digest[32]; uint32_t index; } AssetSlot;
/* An asset's key: its guest pointer and the generation the asset was sent at. p4pkt_asset_changed bumps the generation when the game
 * unlocks a raster or locks a geometry, so the next draw sends the asset again. A geometry's shape (its other array pointers and counts,
 * hashed) is part of its key, as in the GL cache (p4gl_atomic.c cache_lookup_or_build): a world sector of a new map can reuse an old
 * sector's mesh header address with other vertices and UVs, and no lock says so. Rasters have shape 0. */
typedef struct { const void *key; uint64_t shape; uint32_t index, generation, sent; } KeySlot;

/* P4PC_RASTER_STALE=1: each draw hashes its raster's pixels and palette and compares them with the hash at the time the raster was
 * last sent, so a pixel change with no generation bump (no unlock) is said. Debug only: one hash per draw. */
typedef struct { uint64_t content; uint32_t flip; } RasterSent;
static RasterSent sRasterSent[KEY_SLOTS];
static uint32_t sFlip;

static P4PktBuffer *sInto;
static size_t sLen;
static int sOn;
static uint32_t sRecords, sDraws, sAssetCount, sNextAsset;
#ifndef P4_RENDER_PACKET
static AssetSlot sRasters[MAX_ASSETS], sGeoms[MAX_ASSETS];
static uint32_t sRasterCount, sGeomCount;
#endif
static KeySlot sRasterKeys[KEY_SLOTS], sGeomKeys[KEY_SLOTS];
static uint32_t sRasterKeyCount, sGeomKeyCount;
static P4PktLights sLights;
static int sLightsSent;
static uint64_t sNs, sInstructions, sAssetNs, sAssetInstructions;

#ifdef __linux__
static int sPerf = -2;
static uint64_t sT0, sI0;

static uint64_t thread_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

static uint64_t perf_read(void)
{
    uint64_t v = 0;
    if (sPerf < 0 || read(sPerf, &v, sizeof v) != (ssize_t)sizeof v) return 0;
    return v;
}

static void cost_start(void)
{
    sT0 = thread_ns();
    sI0 = perf_read();
}

static void cost_stop(void)
{
    sInstructions += perf_read() - sI0;
    sNs += thread_ns() - sT0;
}

/* First-sight asset work (digest and copy) inside a draw: measured on its own, and still inside the draw's own cost. */
static uint64_t sAT0, sAI0;

static void asset_cost_start(void)
{
    sAT0 = thread_ns();
    sAI0 = perf_read();
}

static void asset_cost_stop(void)
{
    sAssetInstructions += perf_read() - sAI0;
    sAssetNs += thread_ns() - sAT0;
}

static void perf_open(void)
{
    struct perf_event_attr a;
    if (sPerf != -2) return;
    memset(&a, 0, sizeof a);
    a.size = sizeof a;
    a.type = PERF_TYPE_HARDWARE;
    a.config = PERF_COUNT_HW_INSTRUCTIONS;
    a.exclude_kernel = 1;
    a.exclude_hv = 1;
    sPerf = (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
#else
static void cost_start(void) {}
static void cost_stop(void) {}
static void asset_cost_start(void) {}
static void asset_cost_stop(void) {}
static void perf_open(void) {}
#endif

static void *reserve(size_t n)
{
    if (sLen + n > sInto->cap) {
        size_t cap = sInto->cap ? sInto->cap : (size_t)1 << 20;
        while (cap < sLen + n) cap *= 2;
        uint8_t *grown = realloc(sInto->data, cap);
        if (grown == NULL) {
            sOn = 0; /* out of memory: drop the stream, never the frame */
            return NULL;
        }
        sInto->data = grown;
        sInto->cap = cap;
    }
    void *at = sInto->data + sLen;
    sLen += n;
    return at;
}

static void *record(uint32_t tag, size_t size)
{
    size_t padded = (size + 3u) & ~(size_t)3u;
    P4PktChunk *c = reserve(sizeof *c + padded);
    if (c == NULL) return NULL;
    c->tag = tag;
    c->size = (uint32_t)padded;
    memset(c + 1, 0, padded);
    sRecords++;
    return c + 1;
}

static void put(uint8_t **at, const void *src, size_t n)
{
    if (src != NULL && n != 0) memcpy(*at, src, n);
    *at += n;
}

#ifndef P4_RENDER_PACKET
static void digest_raw(const void *a, size_t na, const void *b, size_t nb, uint8_t out[32])
{
    P4ContentDigest d;
    char hex[P4_CONTENT_DIGEST_HEX + 1];
    p4_content_digest_begin(&d);
    if (na) p4_content_digest_update(&d, a, na);
    if (nb) p4_content_digest_update(&d, b, nb);
    p4_content_digest_end(&d, hex);
    for (int i = 0; i < 32; i++) {
        unsigned v;
        sscanf(hex + 2 * i, "%2x", &v);
        out[i] = (uint8_t)v;
    }
}

#endif

static KeySlot *key_slot(KeySlot *keys, const void *key)
{
    uint32_t h = (uint32_t)(uintptr_t)key * 2654435761u; /* Fibonacci hashing: guest pointers are 4- or 16-byte aligned */
    for (uint32_t i = h >> 19;; i = (i + 1) & (KEY_SLOTS - 1))
        if (keys[i].key == key || keys[i].key == NULL) return &keys[i];
}

static int key_lookup(KeySlot *keys, const void *key, uint64_t shape, uint32_t *index)
{
    const KeySlot *k = key_slot(keys, key);
    if (k->key == NULL || k->sent != k->generation || k->shape != shape) return 0;
    *index = k->index;
    return 1;
}

/* Assets no key holds any more, sent as P4PKT_RELEASE at the start of the next stream: the back half draws a stream whole after reading
 * it, so a release inside the stream that last used the asset would free it under that stream's draws. Only the packet build keeps
 * assets across streams, and it has no content dedup, so an index has exactly one key and needs no reference count. */
static uint32_t *sReleases;
static size_t sReleaseCount, sReleaseCap;

static void release_later(uint32_t index)
{
#ifdef P4_RENDER_PACKET
    if (index == P4PKT_NONE) return;
    if (sReleaseCount == sReleaseCap) {
        const size_t cap = sReleaseCap ? sReleaseCap * 2 : 256;
        uint32_t *grown = realloc(sReleases, cap * sizeof *grown);
        if (grown == NULL) return; /* out of memory: the back half frees the asset when its slot is reused */
        sReleases = grown;
        sReleaseCap = cap;
    }
    sReleases[sReleaseCount++] = index;
#else
    (void)index;
#endif
}

/* Stores the key's asset index at its current generation. A full table starts over: every asset is then sent again once. */
static void key_store(KeySlot *keys, uint32_t *count, const void *key, uint64_t shape, uint32_t index)
{
    KeySlot *k = key_slot(keys, key);
    if (k->key == NULL) {
        if (*count >= KEY_SLOTS / 2) {
            for (uint32_t i = 0; i < KEY_SLOTS; i++)
                if (keys[i].key != NULL) release_later(keys[i].index);
            memset(keys, 0, sizeof(KeySlot) * KEY_SLOTS);
            *count = 0;
            k = key_slot(keys, key);
        }
        *k = (KeySlot){key, shape, index, 0, 0};
        (*count)++;
        return;
    }
    if (k->index != index) release_later(k->index);
    k->shape = shape;
    k->index = index;
    k->sent = k->generation;
}

static void key_changed(KeySlot *keys, const void *key)
{
    KeySlot *k = key_slot(keys, key);
    if (k->key != NULL) k->generation++;
}

void p4pkt_raster_changed(const void *raster)
{
    key_changed(sRasterKeys, raster);
}

void p4pkt_geometry_changed(const void *triangles)
{
    key_changed(sGeomKeys, triangles);
}

void p4pkt_raster_released(const void *raster)
{
    KeySlot *k = key_slot(sRasterKeys, raster);
    if (k->key == NULL) return;
    release_later(k->index);
    k->index = P4PKT_NONE;
    k->generation++;
}

#ifdef P4_RENDER_PACKET
/* Every geometry key in address order, so a guest free finds the keys inside the freed block: RW frees a geometry's triangles when the
 * game destroys the geometry (RpGeometryDestroy) and a world's sectors with the world, so a map unload releases its geometry copies. */
static const void *sGeomOrder[KEY_SLOTS / 2];
static uint32_t sGeomOrderCount;

/* One bit per 64 bytes of the guest heap, set where a key of sGeomOrder lies, cleared only with the list: a free whose bytes hold no set
 * bit holds no key, so it skips the search. A Tartarus floor's unload frees about 4,500 blocks; the search was 105 guest instructions
 * each. A key outside the heap has no bit, and a block outside the heap always searches. */
#define GEOM_GRANULE_SHIFT 6
#define GEOM_GRANULES_CHECKED 64 /* a larger block searches: the bits would cost more than the search */
static uint32_t *sGeomGranules, sGeomGranuleWords;
static uintptr_t sGeomHeapLow, sGeomHeapHigh;

static int geom_granule_index(const void *at, uint32_t *index)
{
    if ((uintptr_t)at < sGeomHeapLow || (uintptr_t)at >= sGeomHeapHigh) return 0;
    *index = (uint32_t)(((uintptr_t)at - sGeomHeapLow) >> GEOM_GRANULE_SHIFT);
    return 1;
}

static void geom_granule_mark(const void *key)
{
    uint32_t g;
    if (sGeomGranules != NULL && geom_granule_index(key, &g)) sGeomGranules[g / 32] |= 1u << (g % 32);
}

/* Called once, when the observer is added: the keys already listed get their bits. Without the heap's span or the memory, every free
 * searches. */
static void geom_granules_start(void)
{
    uint32_t begin, end;
    if (p4pc_heap_guest_span(&begin, &end) != 0) return;
    sGeomGranuleWords = (((end - begin) >> GEOM_GRANULE_SHIFT) + 32) / 32;
    sGeomGranules = calloc(sGeomGranuleWords, sizeof *sGeomGranules);
    if (sGeomGranules == NULL) return;
    sGeomHeapLow = (uintptr_t)P4_G2H(begin);
    sGeomHeapHigh = sGeomHeapLow + (end - begin);
    for (uint32_t i = 0; i < sGeomOrderCount; i++) geom_granule_mark(sGeomOrder[i]);
}

static int geom_granules_clear(const void *pointer, size_t size)
{
    uint32_t first, last;
    if (sGeomGranules == NULL || size == 0 || !geom_granule_index(pointer, &first) ||
        size > sGeomHeapHigh - (uintptr_t)pointer)
        return 0;
    last = (uint32_t)(((uintptr_t)pointer + size - 1 - sGeomHeapLow) >> GEOM_GRANULE_SHIFT);
    if (last - first >= GEOM_GRANULES_CHECKED) return 0;
    for (uint32_t g = first; g <= last; g++)
        if (sGeomGranules[g / 32] >> (g % 32) & 1u) return 0;
    return 1;
}

static uint32_t geom_order_find(const void *at)
{
    uint32_t lo = 0, hi = sGeomOrderCount;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        if ((uintptr_t)sGeomOrder[mid] < (uintptr_t)at) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* A new key in sGeomKeys; a full table starts over in key_store, and so does this list. */
static void geom_order_add(const void *triangles)
{
    if (sGeomKeyCount >= KEY_SLOTS / 2) {
        sGeomOrderCount = 0;
        if (sGeomGranules != NULL) memset(sGeomGranules, 0, sGeomGranuleWords * sizeof *sGeomGranules);
    }
    const uint32_t at = geom_order_find(triangles);
    memmove(&sGeomOrder[at + 1], &sGeomOrder[at], (sGeomOrderCount - at) * sizeof *sGeomOrder);
    sGeomOrder[at] = triangles;
    sGeomOrderCount++;
    geom_granule_mark(triangles);
}

static void geometry_freed(const void *pointer, size_t size)
{
    if (geom_granules_clear(pointer, size)) return;
    const uintptr_t end = (uintptr_t)pointer + size;
    for (uint32_t i = geom_order_find(pointer); i < sGeomOrderCount && (uintptr_t)sGeomOrder[i] < end; i++) {
        KeySlot *k = key_slot(sGeomKeys, sGeomOrder[i]);
        if (k->index == P4PKT_NONE) continue;
        release_later(k->index);
        k->index = P4PKT_NONE;
        k->generation++;
    }
}
#endif

#ifndef P4_RENDER_PACKET
/* Content seen before under another key: first sight only, so a scan. */
static int digest_lookup(const AssetSlot *slots, uint32_t count, const uint8_t *digest, uint32_t *index)
{
    for (uint32_t i = 0; i < count; i++) {
        if (memcmp(slots[i].digest, digest, 32) == 0) {
            *index = slots[i].index;
            return 1;
        }
    }
    return 0;
}

static void remember(AssetSlot *slots, uint32_t *count, const uint8_t *digest, uint32_t index)
{
    if (*count >= MAX_ASSETS) return;
    slots[*count].index = index;
    memcpy(slots[(*count)++].digest, digest, 32);
}

#endif

static int raster_stale_enabled(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("P4PC_RASTER_STALE");
        on = e != NULL && e[0] == '1';
    }
    return on;
}

static uint64_t raster_content(const void *pixels, size_t pixelBytes, const void *palette, size_t paletteBytes)
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < pixelBytes; i++) h = (h ^ ((const uint8_t *)pixels)[i]) * 1099511628211ull;
    for (size_t i = 0; i < paletteBytes; i++) h = (h ^ ((const uint8_t *)palette)[i]) * 1099511628211ull;
    return h;
}

static void raster_stale_check(const P4RwRaster *r, uint32_t index, uint64_t content)
{
    static unsigned told, total;
    KeySlot *k = key_slot(sRasterKeys, r);
    RasterSent *sent = &sRasterSent[k - sRasterKeys];
    if (sent->content == content) return;
    total++;
    if (told < 32) {
        told++;
        fprintf(stderr, "p4pkt: raster %u ptr %p gen %u changed since sent at flip %u (now flip %u; %dx%d format 0x%x palette 0x%x; %u so far)\n",
                (unsigned)index, (const void *)r, (unsigned)k->generation, (unsigned)sent->flip, (unsigned)sFlip, (int)r->width,
                (int)r->height, (unsigned)r->cFormat, (unsigned)r->palette, total);
    }
    sent->content = content; /* say each further change once */
    sent->flip = sFlip;
}

static uint32_t raster_asset(uint32_t guest)
{
    uint32_t index;
    if (guest == 0) return P4PKT_NONE;
    const P4RwRaster *r = (const P4RwRaster *)P4_G2H(guest);
    size_t pixelBytes;
    const uint8_t *pixels = p4gl_raster_pixels(r, &pixelBytes);
    size_t paletteBytes = r->palette == 0 ? 0 : (r->cFormat & 0x20u) ? 1024 : (r->cFormat & 0x40u) ? 64 : 0;
    const void *palette = paletteBytes ? P4_G2H(r->palette) : NULL;
    const int stale = raster_stale_enabled();
    const uint64_t content = stale ? raster_content(pixels, pixelBytes, palette, paletteBytes) : 0;
    if (key_lookup(sRasterKeys, r, 0, &index)) {
        if (stale) raster_stale_check(r, index, content);
        return index;
    }
    asset_cost_start();
    uint8_t digest[32] = {0};
#ifndef P4_RENDER_PACKET
    digest_raw(pixels, pixelBytes, palette, paletteBytes, digest);
    /* A camera texture is a render target: two with the same pixels (all still clear) are still two surfaces the game draws apart. */
    const int target = (r->cType & P4_RASTER_TYPE_MASK) == P4_RASTER_TYPE_CAMERATEXTURE;
    if (target || !digest_lookup(sRasters, sRasterCount, digest, &index))
#endif
    {
        P4PktRaster *a = record(P4PKT_RASTER, sizeof *a + pixelBytes + paletteBytes);
        if (a == NULL) {
            asset_cost_stop();
            return P4PKT_NONE;
        }
        index = sNextAsset++;
        sAssetCount++;
        a->guest = guest;
        a->width = r->width;
        a->height = r->height;
        a->depth = p4gl_raster_bits(r);
        a->stride = r->stride;
        a->type = r->cType;
        a->format = r->cFormat;
        a->flags = r->cFlags;
        a->pixelBytes = (uint32_t)pixelBytes;
        a->paletteBytes = (uint32_t)paletteBytes;
        memcpy(a->digest, digest, 32);
        uint8_t *at = (uint8_t *)(a + 1);
        put(&at, pixels, pixelBytes);
        put(&at, palette, paletteBytes);
    }
#ifndef P4_RENDER_PACKET
    if (!target) remember(sRasters, &sRasterCount, digest, index);
#endif
    key_store(sRasterKeys, &sRasterKeyCount, r, 0, index);
    if (stale) {
        RasterSent *sent = &sRasterSent[key_slot(sRasterKeys, r) - sRasterKeys];
        sent->content = content;
        sent->flip = sFlip;
    }
    asset_cost_stop();
    return index;
}

/* A world sector's RpMeshHeader (flags, numMeshes, ..., firstMeshOffset at 12, 16 bytes) and its RpMesh entries (indices, numIndices,
 * material: 12 bytes each). Mirrors p4gl_atomic.c gather_triangles_sector, so the GL backend's index ranges stay valid. */
#define SECTOR_TRISTRIP 1u
#define SECTOR_TRIFAN 2u

static uint32_t u32_at(const void *base, size_t off)
{
    uint32_t v;
    memcpy(&v, (const uint8_t *)base + off, sizeof v);
    return v;
}

/* The sector's meshes as RpTriangle-shaped records (vertIndex[3], matIndex = the mesh number) in the GL backend's order: strips
 * flip the winding of odd triangles, triangles with a repeated or out-of-range index are dropped. Returns the triangle count, -1 on
 * allocation failure; *out is a scratch buffer valid until the next call. */
static int32_t sector_triangles(const void *header, int32_t numVertices, const uint16_t **out)
{
    static uint16_t *scratch;
    static size_t scratchCap;
    const uint32_t flags = u32_at(header, 0);
    const uint32_t numMeshes = u32_at(header, 4) & 0xffffu;
    const uint8_t *meshes = (const uint8_t *)header + 16 + u32_at(header, 12);
    const int listed = (flags & (SECTOR_TRISTRIP | SECTOR_TRIFAN)) == 0;
    size_t cap = 0;
    for (uint32_t k = 0; k < numMeshes; k++) {
        const int32_t ni = (int32_t)u32_at(meshes + 12u * k, 4);
        if (ni > 2) cap += (size_t)ni;
    }
    if (cap * 4 > scratchCap) {
        uint16_t *grown = realloc(scratch, cap * 4 * sizeof *scratch);
        if (grown == NULL) return -1;
        scratch = grown;
        scratchCap = cap * 4;
    }
    int32_t n = 0;
    for (uint32_t k = 0; k < numMeshes; k++) {
        const uint8_t *m = meshes + 12u * k;
        const int32_t ni = (int32_t)u32_at(m, 4);
        const uint32_t ixGuest = u32_at(m, 0);
        if (ixGuest == 0 || ni < 3) continue;
        const uint8_t *ix = P4_G2H(ixGuest);
        for (int32_t i = 0; i + 2 < ni; i += listed ? 3 : 1) {
            uint16_t w[3];
            if (flags & SECTOR_TRIFAN) {
                memcpy(&w[0], ix, 2);
                memcpy(&w[1], ix + 2u * (size_t)(i + 1), 2);
                memcpy(&w[2], ix + 2u * (size_t)(i + 2), 2);
            } else {
                memcpy(w, ix + 2u * (size_t)i, 6);
            }
            if ((flags & SECTOR_TRISTRIP) && (i & 1)) {
                const uint16_t t = w[1];
                w[1] = w[2];
                w[2] = t;
            }
            if (w[0] == w[1] || w[1] == w[2] || w[0] == w[2] || w[0] >= numVertices || w[1] >= numVertices || w[2] >= numVertices) continue;
            uint16_t *tri = scratch + 4 * (size_t)n++;
            tri[0] = w[0];
            tri[1] = w[1];
            tri[2] = w[2];
            tri[3] = (uint16_t)k;
        }
    }
    *out = scratch;
    return n;
}

/* A world sector's normals are RpVertexNormal: three signed bytes (128 is 1.0) and a pad byte. As an RpGeometry's: three floats each. Returns
 * NULL on allocation failure; the result is a scratch buffer valid until the next call. */
static const float *sector_normals(const int8_t *packed, size_t count)
{
    static float *scratch;
    static size_t scratchCount;
    if (count > scratchCount) {
        float *grown = realloc(scratch, count * 3 * sizeof *scratch);
        if (grown == NULL) return NULL;
        scratch = grown;
        scratchCount = count;
    }
    for (size_t i = 0; i < count; i++) {
        for (size_t axis = 0; axis < 3; axis++) scratch[3 * i + axis] = (float)packed[4 * i + axis] * (1.0f / 128.0f);
        p4gl_unit_normal(scratch + 3 * i);
    }
    return scratch;
}

/* FNV-1a over the arrays and counts the GL cache keys an entry on besides the triangles (p4gl_atomic.c cache_lookup_or_build). */
static uint64_t geometry_shape(const P4PktGeomSource *g)
{
    const uintptr_t fields[8] = {(uintptr_t)g->verts, (uintptr_t)g->normals, (uintptr_t)g->prelit, (uintptr_t)g->uv, (uintptr_t)g->uv2,
                                 (uintptr_t)(uint32_t)g->numVertices, (uintptr_t)(uint32_t)g->numTriangles, (uintptr_t)(uint32_t)g->numMaterials};
    const uint8_t *b = (const uint8_t *)fields;
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < sizeof fields; i++) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

static uint32_t geometry_asset(const P4PktGeomSource *g)
{
    uint32_t index;
    const uint64_t shape = geometry_shape(g);
    if (key_lookup(sGeomKeys, g->triangles, shape, &index)) return index;
    {
        static unsigned told;
        const KeySlot *k = key_slot(sGeomKeys, g->triangles);
        if (k->key != NULL && k->sent == k->generation && k->shape != shape && told < 16) {
            told++;
            fprintf(stderr, "p4pkt: geometry key %p (%s) asset %u: same pointer, new arrays (verts %p uv %p, %d vertices, %d triangles); sent again\n",
                    g->triangles, g->sector ? "sector" : "atomic", (unsigned)k->index, g->verts, g->uv, (int)g->numVertices, (int)g->numTriangles);
        }
    }
    asset_cost_start();
    size_t n = (size_t)g->numVertices;
    int skin = g->skinToBone != NULL && g->boneIndices != NULL && g->boneWeights != NULL && g->numBones > 0;
    const void *triangles = g->triangles;
    int32_t numTriangles = g->numTriangles;
    if (g->sector && g->triangles != NULL) {
        const uint16_t *built;
        numTriangles = sector_triangles(g->triangles, g->numVertices, &built);
        if (numTriangles < 0) {
            asset_cost_stop();
            return P4PKT_NONE;
        }
        triangles = built;
    }
    const void *normals = g->normals;
    if (g->sector && g->normals != NULL) {
        normals = sector_normals(g->normals, n);
        if (normals == NULL) {
            asset_cost_stop();
            return P4PKT_NONE;
        }
    }
    size_t bytes[9] = {g->verts ? n * 12 : 0, normals ? n * 12 : 0, g->uv ? n * 8 : 0, g->uv2 ? n * 8 : 0, g->prelit ? n * 4 : 0,
                       triangles == NULL ? 0 : (size_t)numTriangles * 8,
                       skin ? (size_t)g->numBones * 64 : 0, skin ? n * 4 : 0, skin ? n * 16 : 0};
    const void *src[9] = {g->verts, normals, g->uv, g->uv2, g->prelit, triangles, g->skinToBone, g->boneIndices, g->boneWeights};
    uint8_t digest[32] = {0};
    size_t total = 0;
    for (int i = 0; i < 9; i++) total += bytes[i];
#ifndef P4_RENDER_PACKET
    P4ContentDigest d;
    char hex[P4_CONTENT_DIGEST_HEX + 1];
    p4_content_digest_begin(&d);
    for (int i = 0; i < 9; i++)
        if (bytes[i]) p4_content_digest_update(&d, src[i], bytes[i]);
    p4_content_digest_end(&d, hex);
    for (int i = 0; i < 32; i++) {
        unsigned v;
        sscanf(hex + 2 * i, "%2x", &v);
        digest[i] = (uint8_t)v;
    }
    if (!digest_lookup(sGeoms, sGeomCount, digest, &index))
#endif
    {
        P4PktGeometry *a = record(P4PKT_GEOMETRY, sizeof *a + total);
        if (a == NULL) {
            asset_cost_stop();
            return P4PKT_NONE;
        }
        index = sNextAsset++;
        sAssetCount++;
        a->vertexCount = (uint32_t)g->numVertices;
        a->triangleCount = (uint32_t)numTriangles;
        a->materialCount = (uint32_t)g->numMaterials;
        a->flags = (uint32_t)g->flags;
        a->sector = (uint32_t)g->sector;
        a->positionBytes = (uint32_t)bytes[0];
        a->normalBytes = (uint32_t)bytes[1];
        a->uvBytes = (uint32_t)bytes[2];
        a->uv2Bytes = (uint32_t)bytes[3];
        a->prelitBytes = (uint32_t)bytes[4];
        a->triangleBytes = (uint32_t)bytes[5];
        a->boneCount = skin ? (uint32_t)g->numBones : 0;
        a->skinToBoneBytes = (uint32_t)bytes[6];
        a->boneIndexBytes = (uint32_t)bytes[7];
        a->boneWeightBytes = (uint32_t)bytes[8];
        memcpy(a->digest, digest, 32);
        uint8_t *at = (uint8_t *)(a + 1);
        for (int i = 0; i < 9; i++) put(&at, src[i], bytes[i]);
    }
#ifndef P4_RENDER_PACKET
    remember(sGeoms, &sGeomCount, digest, index);
#endif
#ifdef P4_RENDER_PACKET
    if (key_slot(sGeomKeys, g->triangles)->key == NULL) geom_order_add(g->triangles);
#endif
    key_store(sGeomKeys, &sGeomKeyCount, g->triangles, shape, index);
    asset_cost_stop();
    return index;
}

void p4pkt_state_now(P4PktState *s)
{
    uint32_t written;
    const uint32_t *const states = p4gl_render_states(&written);
#define STATE_OR(id, unset) ((written >> (id) & 1u) != 0u ? states[id] : (unset))
    memset(s, 0, sizeof *s);
    s->zTest = (uint8_t)(STATE_OR(P4GL_RS_ZTESTENABLE, 1u) != 0);
    s->zWrite = (uint8_t)(STATE_OR(P4GL_RS_ZWRITEENABLE, 1u) != 0);
    s->cull = (uint8_t)STATE_OR(P4GL_RS_CULLMODE, 1u);
    s->vertexAlpha = (uint8_t)(STATE_OR(P4GL_RS_VERTEXALPHAENABLE, 0u) != 0);
    s->srcBlend = (uint8_t)STATE_OR(10u, 0u); /* rwRENDERSTATESRCBLEND */
    s->dstBlend = (uint8_t)STATE_OR(11u, 0u); /* rwRENDERSTATEDESTBLEND */
    s->fog = (uint8_t)(STATE_OR(P4GL_RS_FOGENABLE, 0u) != 0);
    s->date = (uint8_t)p4gl_sky_date();
    s->alpha1 = p4gl_sky_alpha_raw();
    s->test1 = p4gl_sky_test_raw();
    s->frameMask = p4gl_frame_mask_get();
    s->texture = STATE_OR(P4GL_RS_TEXTURERASTER, 0u);
    s->filter = STATE_OR(P4GL_RS_TEXTUREFILTER, 0u);
    s->addressU = STATE_OR(P4GL_RS_TEXTUREADDRESSU, 0u);
    s->addressV = STATE_OR(P4GL_RS_TEXTUREADDRESSV, 0u);
    s->fogColor = STATE_OR(P4GL_RS_FOGCOLOR, 0u);
#undef STATE_OR
    s->materialColour = 0xffffffffu;
    s->alphaFix = s->alpha1 >> 24; /* the RpSky ALPHA_1 word keeps FIX in bits 24-31 */
}

/* The draw's state as the record holds it: the texture as a raster asset, the state of the render states when the caller gave none. */
static void state_of(const P4PktState *given, P4PktState *s)
{
    if (given != NULL) {
        *s = *given;
    } else {
        p4pkt_state_now(s);
    }
    s->texture = raster_asset(s->texture);
}

int p4pkt_active(void)
{
    return sOn;
}

void p4pkt_begin(P4PktBuffer *into, uint32_t flip, uint32_t canvasWidth, uint32_t canvasHeight)
{
    perf_open();
    sInto = into;
    sFlip = flip;
    sLen = 0;
    sRecords = sDraws = sAssetCount = 0;
#ifndef P4_RENDER_PACKET
    /* A capture is one self-contained flip: its assets are keyed by content, from index 0. The packet build's consumer keeps every
     * asset it was sent, so there the keys and indices live across streams. */
    sNextAsset = sRasterCount = sGeomCount = sRasterKeyCount = sGeomKeyCount = 0;
    memset(sRasterKeys, 0, sizeof sRasterKeys);
    memset(sGeomKeys, 0, sizeof sGeomKeys);
#else
    static int observing;
    if (!observing) {
        observing = p4pc_heap_observer_add(geometry_freed) == 0;
        if (observing) geom_granules_start();
    }
#endif
    sLightsSent = 0;
    sNs = sInstructions = sAssetNs = sAssetInstructions = 0;
    sOn = 1;
    cost_start();
    P4PktFile *f = record(P4PKT_FILE, sizeof *f);
    if (f != NULL) *f = (P4PktFile){P4PKT_MAGIC, P4PKT_VERSION, flip, canvasWidth, canvasHeight};
    for (size_t i = 0; i < sReleaseCount; i++) {
        P4PktRelease *r = record(P4PKT_RELEASE, sizeof *r);
        if (r != NULL) r->index = sReleases[i];
    }
    sReleaseCount = 0;
    P4PktFrameBegin *b = record(P4PKT_FRAME_BEGIN, sizeof *b);
    if (b != NULL) {
        for (uint32_t i = 0; i < 24; i++) b->renderStates[i] = p4gl_render_state_or(i, 0u);
        b->alpha1 = p4gl_sky_alpha_raw();
        b->test1 = p4gl_sky_test_raw();
        b->frameMask = p4gl_frame_mask_get();
    }
    cost_stop();
}

const uint8_t *p4pkt_end(size_t *size)
{
    if (!sOn) return NULL;
    P4PktFrameEnd *e = record(P4PKT_FRAME_END, sizeof *e);
    if (e != NULL) *e = (P4PktFrameEnd){sRecords, sDraws, (uint32_t)sLen, sAssetCount, sNs, sInstructions, sAssetNs, sAssetInstructions};
    sOn = 0;
    *size = sLen;
    return sInto->data;
}

void p4pkt_target_begin(uint32_t rasterGuest, uint32_t cameraGuest)
{
    if (!sOn) return;
    cost_start();
    const uint32_t raster = raster_asset(rasterGuest);
    P4PktTarget *t = record(P4PKT_TARGET_BEGIN, sizeof *t);
    if (t != NULL) *t = (P4PktTarget){raster, cameraGuest};
    cost_stop();
}

void p4pkt_target_end(uint32_t rasterGuest, uint32_t cameraGuest)
{
    if (!sOn) return;
    cost_start();
    const uint32_t raster = raster_asset(rasterGuest);
    P4PktTarget *t = record(P4PKT_TARGET_END, sizeof *t);
    if (t != NULL) *t = (P4PktTarget){raster, cameraGuest};
    cost_stop();
}

void p4pkt_clear(uint32_t flags, uint32_t colour, float depth)
{
    if (!sOn) return;
    cost_start();
    P4PktClear *c = record(P4PKT_CLEAR, sizeof *c);
    if (c != NULL) *c = (P4PktClear){flags, colour, depth};
    cost_stop();
}

void p4pkt_camera(const P4PktCamera *camera)
{
    if (!sOn) return;
    cost_start();
    P4PktCamera *c = record(P4PKT_CAMERA, sizeof *c);
    if (c != NULL) *c = *camera;
    cost_stop();
}

void p4pkt_draw_mesh(const P4PktState *drawState, const P4PktGeomSource *geom, uint32_t materialGuest, uint32_t materialIndex, uint32_t indexCount, const void *world, const void *nodes, uint32_t boneCount)
{
    static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (!sOn) return;
    cost_start();
    P4PktState state;
    state_of(drawState, &state);
    uint32_t geometry = geometry_asset(geom);
    if (nodes == NULL) boneCount = 0;
    P4PktDrawMesh *d = record(P4PKT_DRAW_MESH, sizeof *d + (size_t)boneCount * 64);
    if (d != NULL) {
        d->state = state;
        d->geometry = geometry;
        d->material = materialGuest;
        d->materialIndex = materialIndex;
        d->indexCount = indexCount;
        d->sector = (uint32_t)geom->sector;
        d->boneCount = boneCount;
        memcpy(d->world, world != NULL ? world : identity, sizeof d->world);
        uint8_t *at = (uint8_t *)(d + 1);
        put(&at, nodes, (size_t)boneCount * 64);
        sDraws++;
    }
    cost_stop();
}

void p4pkt_draw_im(const P4PktState *drawState, uint32_t tag, uint32_t primitive, const void *vertices, uint32_t vertexCount, uint32_t vertexSize, const void *indices, uint32_t indexCount, uint32_t indexSize)
{
    if (!sOn) return;
    cost_start();
    P4PktState state;
    state_of(drawState, &state);
    size_t vb = (size_t)vertexCount * vertexSize, ib = indices != NULL ? (size_t)indexCount * indexSize : 0;
    P4PktDrawIm *d = record(tag, sizeof *d + vb + ib);
    if (d != NULL) {
        d->state = state;
        d->primitive = primitive;
        d->vertexCount = vertexCount;
        d->vertexSize = vertexSize;
        d->indexCount = indices != NULL ? indexCount : 0;
        d->indexSize = indices != NULL ? indexSize : 0;
        uint8_t *at = (uint8_t *)(d + 1);
        put(&at, vertices, vb);
        put(&at, indices, ib);
        sDraws++;
    }
    cost_stop();
}

void p4pkt_present(uint32_t flip)
{
    if (!sOn) return;
    cost_start();
    P4PktPresent *p = record(P4PKT_PRESENT, sizeof *p);
    if (p != NULL) p->flip = flip;
    cost_stop();
}

void p4pkt_lights(const P4PktLights *lights)
{
    if (!sOn || (sLightsSent && memcmp(lights, &sLights, sizeof sLights) == 0)) return;
    cost_start();
    P4PktLights *l = record(P4PKT_LIGHTS, sizeof *l);
    if (l != NULL) {
        *l = *lights;
        sLights = *lights;
        sLightsSent = 1;
    }
    cost_stop();
}

void p4pkt_material(const P4PktMaterial *material)
{
    if (!sOn) return;
    cost_start();
    uint32_t dual = raster_asset(material->dualTexture), env = raster_asset(material->envTexture);
    P4PktMaterial *m = record(P4PKT_MATERIAL, sizeof *m);
    if (m != NULL) {
        *m = *material;
        m->dualTexture = dual;
        m->envTexture = env;
    }
    cost_stop();
}
