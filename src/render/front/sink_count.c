/* The packet build's consumer (P3_RENDER=packet): the front half (packet/p4pkt_front.c) records every flip from its first camera
 * update to its present; the sink walks the flip's packets by tag, which proves the stream is well-formed, counts them, prints one
 * line every 300 flips and lets p4pkt_begin reuse the buffer. The Vita driver's first consumer (design-ingame-driver.md section 2). On the
 * Vita the stream is recorded straight into a render slot (live.c), which p3gxm_submit hands to the render thread. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "p4pc/platform.h"
#include "../packet/p4pkt.h"
#ifdef __vita__
#include "../gxm/gxm.h"
#endif

#define SINK_PERIOD 300u

typedef struct { uint64_t records, bytes, draws, assets, flips; uint32_t tags[P4PKT_TAG_COUNT]; } SinkCount;

static SinkCount sPeriod;

/* Every geometry asset the stream has sent, by asset index (assets are numbered in order across streams): the traced flip's mesh draws
 * are printed per geometry, in capture-summary.py's terms, to compare with a capture. */
typedef struct { uint32_t vertices, triangles, materials, sector, draws; } SinkGeometry;
static SinkGeometry *sGeoms;
static uint32_t sGeomCap, sAssetsSeen;

static int dump_wanted(void);
static void keep_asset(uint32_t index, const uint8_t *record, uint32_t size);

static void sink_geometry(const P4PktGeometry *g)
{
    const uint32_t index = sAssetsSeen;
    if (index >= sGeomCap) {
        const uint32_t cap = index * 2u + 256u;
        SinkGeometry *grown = realloc(sGeoms, cap * sizeof *grown);
        if (grown == NULL) return;
        memset(grown + sGeomCap, 0, (cap - sGeomCap) * sizeof *grown);
        sGeoms = grown;
        sGeomCap = cap;
    }
    sGeoms[index] = (SinkGeometry){g->vertexCount, g->triangleCount, g->materialCount, g->sector, 0};
}

static void print_geometries(uint32_t flip)
{
    for (uint32_t i = 0; i < sGeomCap; i++) {
        SinkGeometry *g = &sGeoms[i];
        if (g->draws == 0) continue;
        fprintf(stderr, "p4sink: flip %u geometry %u: %u v %u t %u m %s, %u draws\n", flip, i, g->vertices, g->triangles, g->materials,
                g->sector ? "sector" : "atomic", g->draws);
        g->draws = 0;
    }
}

/* P4PC_SINK_FLIP=<flip>: also print that flip's own counts, to compare with a P4PC_FRAME_CAPTURE of the GL build. */
static int flip_traced(uint32_t flip)
{
    static long traced = -2;
    if (traced == -2) {
        const char *e = getenv("P4PC_SINK_FLIP");
        traced = e != NULL ? atol(e) : -1;
    }
    return traced >= 0 && (uint32_t)traced == flip;
}

/* Called where a camera update begins: the flip's first one starts its stream. */
void p4pkt_rec_camera_begin(void)
{
    if (p4pkt_active()) return;
#ifdef __vita__
    p4pkt_begin(p3gxm_stream_slot(), p4pc_flip_count(), 640u, 448u);
#else
    static P4PktBuffer stream;
    p4pkt_begin(&stream, p4pc_flip_count(), 640u, 448u);
#endif
}

int p4pkt_rec_traced(void)
{
    return p4pkt_active() && flip_traced(p4pc_flip_count());
}

/* The traced flip's Im3D draws one per line, with the clip-space bounds of their vertices (40-byte P4ClipVertex: x, y, z, w first). */
static void sink_im3d(const uint8_t *body, uint32_t size, uint32_t flip, uint32_t index)
{
    P4PktDrawIm d;
    float lo[4] = {1e30f, 1e30f, 1e30f, 1e30f}, hi[4] = {-1e30f, -1e30f, -1e30f, -1e30f};

    memcpy(&d, body, sizeof d);
    if (d.vertexSize >= 16u && (uint64_t)d.vertexCount * d.vertexSize <= size - sizeof d) {
        for (uint32_t v = 0; v < d.vertexCount; v++) {
            float pos[4];
            memcpy(pos, body + sizeof d + (size_t)v * d.vertexSize, sizeof pos);
            for (int c = 0; c < 4; c++) {
                if (pos[c] < lo[c]) lo[c] = pos[c];
                if (pos[c] > hi[c]) hi[c] = pos[c];
            }
        }
    }
    fprintf(stderr, "p4sink: flip %u im3d %u: prim %u, %u v x%u, %u i x%u, raster %08x, colour %08x, alpha1 %08x, test1 %08x, z %u/%u; "
                    "x %.4f..%.4f y %.4f..%.4f z %.4f..%.4f w %.4f..%.4f\n",
            flip, index, d.primitive, d.vertexCount, d.vertexSize, d.indexCount, d.indexSize, d.state.texture, d.state.materialColour,
            d.state.alpha1, d.state.test1, d.state.zTest, d.state.zWrite, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], lo[3], hi[3]);
}

static void sink_frame(const uint8_t *bytes, size_t size, uint32_t flip)
{
    uint32_t tags[P4PKT_TAG_COUNT] = {0};
    uint32_t records = 0;
    size_t at = 0;

    while (at + sizeof(P4PktChunk) <= size) {
        P4PktChunk chunk;
        memcpy(&chunk, bytes + at, sizeof chunk);
        if (chunk.tag == 0 || chunk.tag >= P4PKT_TAG_COUNT || chunk.size > size - at - sizeof chunk) {
            fprintf(stderr, "p4sink: flip %u: bad record %u at byte %zu (tag %u, size %u)\n", flip, records, at, chunk.tag, chunk.size);
            return;
        }
        const uint8_t *body = bytes + at + sizeof chunk;
        if (chunk.tag == P4PKT_GEOMETRY && chunk.size >= sizeof(P4PktGeometry)) {
            P4PktGeometry g;
            memcpy(&g, body, sizeof g);
            sink_geometry(&g);
        }
        if (chunk.tag == P4PKT_RASTER || chunk.tag == P4PKT_GEOMETRY) {
            if (dump_wanted()) keep_asset(sAssetsSeen, bytes + at, (uint32_t)(sizeof chunk + chunk.size));
            sAssetsSeen++;
        }
        if (chunk.tag == P4PKT_DRAW_IM3D && chunk.size >= sizeof(P4PktDrawIm) && flip_traced(flip)) sink_im3d(body, chunk.size, flip, tags[chunk.tag]);
        if (chunk.tag == P4PKT_DRAW_MESH && chunk.size >= sizeof(P4PktDrawMesh) && flip_traced(flip)) {
            P4PktDrawMesh d;
            memcpy(&d, body, sizeof d);
            if (d.geometry < sGeomCap) sGeoms[d.geometry].draws++;
        }
        tags[chunk.tag]++;
        records++;
        at += sizeof chunk + chunk.size;
    }
    if (at != size) fprintf(stderr, "p4sink: flip %u: %zu trailing bytes\n", flip, size - at);

    uint32_t draws = tags[P4PKT_DRAW_MESH] + tags[P4PKT_DRAW_IM2D] + tags[P4PKT_DRAW_IM3D] + tags[P4PKT_DRAW_PTANK];
    uint32_t assets = tags[P4PKT_RASTER] + tags[P4PKT_GEOMETRY];
    if (flip_traced(flip)) {
        fprintf(stderr, "p4sink: flip %u: %u records, %zu bytes, %u draws (mesh %u, im2d %u, im3d %u, ptank %u), %u assets; frame %u, targets %u/%u, camera %u, clear %u, present %u\n",
                flip, records, size, draws, tags[P4PKT_DRAW_MESH], tags[P4PKT_DRAW_IM2D], tags[P4PKT_DRAW_IM3D], tags[P4PKT_DRAW_PTANK], assets, tags[P4PKT_FRAME_BEGIN], tags[P4PKT_TARGET_BEGIN], tags[P4PKT_TARGET_END],
                tags[P4PKT_CAMERA], tags[P4PKT_CLEAR], tags[P4PKT_PRESENT]);
        print_geometries(flip);
    }
    sPeriod.records += records;
    sPeriod.bytes += size;
    sPeriod.draws += draws;
    sPeriod.assets += assets;
    sPeriod.flips++;
    for (uint32_t t = 0; t < P4PKT_TAG_COUNT; t++) sPeriod.tags[t] += tags[t];
}

/* P4PC_SINK_DUMP=<path>: the traced flip's stream written as a self-contained capture, for capture-summary.py and the replay app. The
 * packet build numbers assets across streams, so the sink keeps a copy of every asset record it was sent (only while a dump is asked
 * for); the dump puts each asset the flip references first, numbered from 0, and rewrites the references. */
typedef struct { uint8_t *record; uint32_t size, newIndex; } SinkAsset;
static SinkAsset *sAssets;
static uint32_t sAssetCap;

static int dump_wanted(void)
{
    static int wanted = -1;
    if (wanted < 0) wanted = getenv("P4PC_SINK_DUMP") != NULL;
    return wanted;
}

static void keep_asset(uint32_t index, const uint8_t *record, uint32_t size)
{
    if (index >= sAssetCap) {
        const uint32_t cap = index * 2u + 256u;
        SinkAsset *grown = realloc(sAssets, cap * sizeof *grown);
        if (grown == NULL) return;
        memset(grown + sAssetCap, 0, (cap - sAssetCap) * sizeof *grown);
        sAssets = grown;
        sAssetCap = cap;
    }
    uint8_t *copy = malloc(size);
    if (copy == NULL) return;
    memcpy(copy, record, size);
    free(sAssets[index].record);
    sAssets[index] = (SinkAsset){copy, size, P4PKT_NONE};
}

/* Maps one reference to its dump index, claiming the next one on first sight. 0: the asset was never kept. */
static int dump_ref(uint32_t *ref, uint32_t *next)
{
    if (*ref == P4PKT_NONE) return 1;
    if (*ref >= sAssetCap || sAssets[*ref].record == NULL) return 0;
    if (sAssets[*ref].newIndex == P4PKT_NONE) sAssets[*ref].newIndex = (*next)++;
    *ref = sAssets[*ref].newIndex;
    return 1;
}

static void dump_stream(const uint8_t *bytes, size_t size, uint32_t flip)
{
    const char *path = getenv("P4PC_SINK_DUMP");
    if (path == NULL || bytes == NULL) return;
    uint8_t *stream = malloc(size);
    if (stream == NULL) return;
    memcpy(stream, bytes, size);
    for (uint32_t i = 0; i < sAssetCap; i++) sAssets[i].newIndex = P4PKT_NONE;

    uint32_t next = 0, missing = 0;
    for (size_t at = 0; at + sizeof(P4PktChunk) <= size;) {
        P4PktChunk chunk;
        memcpy(&chunk, stream + at, sizeof chunk);
        uint8_t *body = stream + at + sizeof chunk;
        at += sizeof chunk + chunk.size;
        uint32_t *refs[3] = {NULL, NULL, NULL};
        switch (chunk.tag) {
        case P4PKT_DRAW_MESH:
            refs[0] = (uint32_t *)(body + offsetof(P4PktState, texture));
            refs[1] = (uint32_t *)(body + offsetof(P4PktDrawMesh, geometry));
            break;
        case P4PKT_DRAW_IM2D:
        case P4PKT_DRAW_IM3D:
            refs[0] = (uint32_t *)(body + offsetof(P4PktState, texture));
            break;
        case P4PKT_MATERIAL:
            refs[0] = (uint32_t *)(body + offsetof(P4PktMaterial, dualTexture));
            refs[1] = (uint32_t *)(body + offsetof(P4PktMaterial, envTexture));
            break;
        case P4PKT_TARGET_BEGIN:
        case P4PKT_TARGET_END:
            refs[0] = (uint32_t *)(body + offsetof(P4PktTarget, raster));
            break;
        case P4PKT_RELEASE: /* an asset of an earlier stream, not in the dump */
            memset(body, 0xff, sizeof(P4PktRelease));
            break;
        default:
            break;
        }
        for (int r = 0; r < 3; r++) {
            if (refs[r] == NULL) continue;
            uint32_t ref;
            memcpy(&ref, refs[r], sizeof ref);
            if (!dump_ref(&ref, &next)) missing++;
            memcpy(refs[r], &ref, sizeof ref);
        }
    }

    FILE *f = fopen(path, "wb");
    int ok = f != NULL;
    size_t written = 0;
    for (size_t at = 0; ok && at + sizeof(P4PktChunk) <= size;) {
        P4PktChunk chunk;
        memcpy(&chunk, stream + at, sizeof chunk);
        const size_t length = sizeof chunk + chunk.size;
        if (chunk.tag != P4PKT_RASTER && chunk.tag != P4PKT_GEOMETRY) {
            ok = fwrite(stream + at, 1, length, f) == length;
            written += length;
        }
        if (ok && chunk.tag == P4PKT_FILE) {
            for (uint32_t n = 0; ok && n < next; n++)
                for (uint32_t i = 0; i < sAssetCap; i++) {
                    if (sAssets[i].record == NULL || sAssets[i].newIndex != n) continue;
                    ok = fwrite(sAssets[i].record, 1, sAssets[i].size, f) == sAssets[i].size;
                    written += sAssets[i].size;
                    break;
                }
        }
        at += length;
    }
    if (f != NULL && fclose(f) != 0) ok = 0;
    free(stream);
    fprintf(stderr, "p4sink: flip %u stream %s %s (%zu bytes, %u assets, %u references to assets never kept)\n", flip,
            ok ? "written to" : "could not be written to", path, written, next, missing);
}

/* Called before the flip is shown: ends the flip's stream and counts it. */
void p4pkt_rec_present(void)
{
    size_t size = 0;
    uint32_t flip = p4pc_flip_count();

    if (!p4pkt_active()) return;
    p4pkt_present(flip);
    const uint8_t *bytes = p4pkt_end(&size);
    sink_frame(bytes, size, flip);
    if (flip_traced(flip)) dump_stream(bytes, size, flip);
#ifdef __vita__
    p3gxm_submit(size);
#endif
    if (flip % SINK_PERIOD != 0) return;
    fprintf(stderr, "p4sink: flips %u-%u (%llu streams): %llu records, %llu bytes, %llu draws, %llu assets; targets %u, cameras %u, presents %u\n",
            flip + 1u - (uint32_t)sPeriod.flips, flip, (unsigned long long)sPeriod.flips, (unsigned long long)sPeriod.records,
            (unsigned long long)sPeriod.bytes, (unsigned long long)sPeriod.draws, (unsigned long long)sPeriod.assets,
            sPeriod.tags[P4PKT_TARGET_BEGIN], sPeriod.tags[P4PKT_CAMERA], sPeriod.tags[P4PKT_PRESENT]);
    memset(&sPeriod, 0, sizeof sPeriod);
}
