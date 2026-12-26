/* The packet build's draw entry points (P3_RENDER=packet). The atomic entry records mesh packets; Im2D, Im3D and
 * PTank go through p4rw_im.c. Each returns as the GL path does when it has drawn; the movie draw says once that it recorded nothing. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "p4gl.h"
#include "p4rw_atomic.h"
#include "p4rw_im.h"
#include "packet/p4pkt.h"
#include "smap_uv.h"
#include "p4pc/gmem.h"

static void unrecorded(const char *entry, int *said)
{
    if (*said) return;
    *said = 1;
    fprintf(stderr, "p4pkt: %s records no packets yet in the packet build\n", entry);
}

/* Does the game rewrite a skinned geometry's weights, bone indices or vertices without a
 * geometry lock? The asset keys (pointer + lock generation) rest on "no". P4PC_OBJ3=1 turns the check on: each skinned geometry keeps a
 * copy of those bytes; a change while lockedSinceLastInst is 0 and the pointers are the same prints one line (the first 40, then a count
 * at every 300th change). A dungeon fight and a boss fight printed none. */
#define P4_OBJ3_MAX 512
typedef struct {
    const void *geometry, *verts, *weights, *indices;
    int32_t numVertices;
    uint8_t *copy;
} Obj3Entry;
static Obj3Entry sObj3[P4_OBJ3_MAX];
static unsigned sObj3Changes;

static void obj3_check(const P4GeomView *g, const void *geometry, const void *skin)
{
    const void *weights = ptr_at(skin, P4_SKIN_WEIGHTS);
    const void *indices = ptr_at(skin, P4_SKIN_INDICES);
    const size_t vBytes = (size_t)g->numVertices * 12u, wBytes = (size_t)g->numVertices * 16u, iBytes = (size_t)g->numVertices * 4u;
    Obj3Entry *e = NULL;

    if (g->verts == NULL || weights == NULL || indices == NULL || g->numVertices <= 0) return;
    for (unsigned i = 0; i < P4_OBJ3_MAX; i++) {
        if (sObj3[i].geometry == geometry || sObj3[i].geometry == NULL) { e = &sObj3[i]; break; }
    }
    if (e == NULL) return;
    const int same = e->geometry == geometry && e->verts == g->verts && e->weights == weights && e->indices == indices &&
                     e->numVertices == g->numVertices && e->copy != NULL;
    if (same && g->locked == 0) {
        const int dv = memcmp(e->copy, g->verts, vBytes) != 0;
        const int dw = memcmp(e->copy + vBytes, weights, wBytes) != 0;
        const int di = memcmp(e->copy + vBytes + wBytes, indices, iBytes) != 0;
        if (dv || dw || di) {
            sObj3Changes++;
            if (sObj3Changes <= 40 || sObj3Changes % 300 == 0)
                fprintf(stderr, "p4obj3: change %u: geometry %08x (%d vertices) changed with lock 0, pointers unchanged:%s%s%s\n", sObj3Changes,
                        (unsigned)P4_H2G(geometry), (int)g->numVertices, dv ? " vertices" : "", dw ? " weights" : "", di ? " indices" : "");
        }
    }
    if (!same) {
        free(e->copy);
        e->copy = malloc(vBytes + wBytes + iBytes);
    }
    e->geometry = geometry;
    e->verts = g->verts;
    e->weights = weights;
    e->indices = indices;
    e->numVertices = g->numVertices;
    if (e->copy != NULL) {
        memcpy(e->copy, g->verts, vBytes);
        memcpy(e->copy + vBytes, weights, wBytes);
        memcpy(e->copy + vBytes + wBytes, indices, iBytes);
    }
}

static int obj3_enabled(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("P4PC_OBJ3");
        on = e != NULL && e[0] == '1';
    }
    return on;
}

#define P4_CAMERA_NEAR 128 /* RwCamera.nearPlane */

/* What the bucket counts need of a geometry or sector, kept per geometry as the GL cache keeps its index ranges (p4gl_atomic.c
 * cache_lookup_or_build): the same key (the array pointers and counts), made again when the geometry was locked since its last draw.
 * Gathering and counting every triangle on every draw was a quarter of the boss fight's game thread. A set of four
 * holds the last geometries whose triangles pointers hashed there: with one, two geometries of a battle that shared a slot evicted each
 * other on every pass, nine gathers a flip. */
typedef struct {
    const void *triangles, *verts, *normals, *prelit, *uv, *uv2;
    int32_t numVertices, numTriangles, numMaterials;
    uint32_t *counts; /* the indices of each bucket (numMaterials + 1), every triangle drawn */
    P4Tri *tris;      /* the triangles, kept from the geometry's first draw across the near plane (NULL until then) */
    int32_t numTris;
} BucketEntry;
#define BUCKET_SET_BITS 8
#define BUCKET_WAYS 4u
static BucketEntry sBuckets[1u << BUCKET_SET_BITS][BUCKET_WAYS];

/* The entry of that triangles pointer, else the set's next one to reuse. */
static BucketEntry *bucket_slot(const void *triangles)
{
    static uint8_t next[1u << BUCKET_SET_BITS];
    const uint32_t set = ((uint32_t)(uintptr_t)triangles * 2654435761u) >> (32 - BUCKET_SET_BITS);
    for (uint32_t way = 0; way < BUCKET_WAYS; way++)
        if (sBuckets[set][way].triangles == triangles) return &sBuckets[set][way];
    return &sBuckets[set][next[set]++ % BUCKET_WAYS];
}

/* The geometry's entry, with its triangles when withTriangles; NULL when out of memory. */
static const BucketEntry *bucket_entry(const P4GeomView *g, int withTriangles)
{
    BucketEntry *e = bucket_slot(g->triangles);
    const int hit = g->locked == 0 && e->counts != NULL && e->triangles == g->triangles && e->verts == g->verts &&
                    e->normals == g->normals && e->prelit == g->prelit && e->uv == g->uv && e->uv2 == g->uv2 &&
                    e->numVertices == g->numVertices && e->numTriangles == g->numTriangles && e->numMaterials == g->numMaterials;
    if (hit && (e->tris != NULL || !withTriangles)) return e;
    P4Tri *tris = NULL;
    const int32_t n = p4rw_gather_triangles(g, &tris);
    if (n < 0) return NULL;
    if (!hit) {
        uint32_t *counts = calloc((size_t)g->numMaterials + 1u, sizeof *counts);
        if (counts == NULL) {
            free(tris);
            return NULL;
        }
        for (int32_t t = 0; t < n; t++) counts[tris[t].bucket] += 3u;
        free(e->counts);
        free(e->tris);
        *e = (BucketEntry){g->triangles, g->verts, g->normals, g->prelit, g->uv, g->uv2, g->numVertices, g->numTriangles, g->numMaterials,
                           counts, NULL, 0};
    }
    if (withTriangles) {
        e->tris = tris;
        e->numTris = n;
    } else {
        free(tris);
    }
    return e;
}

/* The indices (3 per triangle) of every material bucket, from the triangles the GL cache draws (p4rw_gather_triangles: bad and
 * degenerate triangles dropped). When a vertex lies closer than the near plane, the GL path draws a copy clipped there
 * (p4gl_atomic.c clip_prepare): a triangle wholly behind the plane goes, and a bucket left empty is not drawn. The packet build
 * sends the same draws, each with its whole bucket: the back half's GPU clips at the near plane, which cuts what GL's copy cuts (a
 * triangle behind the plane draws nothing either way). Skinned meshes are not clipped (positions = NULL). */
static void bucket_counts(const P4GeomView *g, const float *positions, const float mvp[16], float nearPlane, uint32_t *counts)
{
    static int nearOn = -1;
    if (nearOn < 0) {
        const char *v = getenv("P4PC_NEARPLANE");
        nearOn = v == NULL || strcmp(v, "0") != 0;
    }
    int clip = nearOn && positions != NULL && g->numVertices > 0 && fabsf(mvp[3]) + fabsf(mvp[7]) + fabsf(mvp[11]) >= 1e-6f;
    if (clip) {
        clip = 0;
        for (int32_t i = 0; i < g->numVertices && !clip; i++)
            clip = mvp[3] * positions[3 * i] + mvp[7] * positions[3 * i + 1] + mvp[11] * positions[3 * i + 2] + mvp[15] < nearPlane;
    }
    const BucketEntry *e = bucket_entry(g, clip);
    if (e == NULL) return;
    if (!clip) {
        memcpy(counts, e->counts, sizeof(uint32_t) * ((size_t)g->numMaterials + 1u));
        return;
    }
    const P4Tri *tris = e->tris;
    const int32_t n = e->numTris;
    const float wClip = nearPlane * 1.001f + 1e-4f;
    static int wholeBuckets = -1;
    if (wholeBuckets < 0) {
        const char *v = getenv("P4PC_GXM_WHOLE_BUCKETS");
        wholeBuckets = v == NULL || strcmp(v, "0") != 0;
    }
    if (!wholeBuckets) {
        /* The older rule, for the bisect: drop each triangle wholly behind the plane, so the bucket says fewer indices than the back
         * half draws (the "the stream says N indices" lines). */
        for (int32_t t = 0; t < n; t++) {
            int in = 0;
            for (int k = 0; k < 3 && !in; k++) {
                const uint32_t v = tris[t].idx[k];
                in = mvp[3] * positions[3 * v] + mvp[7] * positions[3 * v + 1] + mvp[11] * positions[3 * v + 2] + mvp[15] >= wClip;
            }
            if (in) counts[tris[t].bucket] += 3u;
        }
        return;
    }
    static uint8_t front[P4_ATOMIC_MAX_MATERIALS + 1];
    memset(front, 0, sizeof(uint8_t) * ((size_t)g->numMaterials + 1u));
    for (int32_t t = 0; t < n; t++) {
        if (front[tris[t].bucket]) continue;
        for (int k = 0; k < 3; k++) {
            const uint32_t v = tris[t].idx[k];
            front[tris[t].bucket] |= mvp[3] * positions[3 * v] + mvp[7] * positions[3 * v + 1] + mvp[11] * positions[3 * v + 2] + mvp[15] >= wClip;
        }
    }
    for (int32_t b = 0; b <= g->numMaterials; b++)
        counts[b] = front[b] ? e->counts[b] : 0u;
}

int p4gl_atomic_draw(void *atomic)
{
    P4GeomView gv;
    const void *geometry = NULL;
    const void *skin = NULL;
    const void *hier = NULL;
    const void *world = NULL;
    static uint32_t counts[P4_ATOMIC_MAX_MATERIALS + 1];

    if (atomic == NULL) return 0;
    const int sector = *(const uint8_t *)atomic == P4_SECTOR_TYPE_ATOMIC;
    if (!sector && *(const uint8_t *)atomic != P4_OBJECT_ATOMIC) return 0;
    if (!sector) {
        /* RenderWare's pipeline reads the atomic's LTM through RwFrameGetLTM, which brings a dirty frame up to date, as p4gl_atomic.c
         * does: a frame moved inside the camera update (the critical hit's line nova) has only its modelling matrix current here. */
        extern void *func_004cb2f0(void *frame);
        void *frame = (void *)ptr_at(atomic, P4_ATOMIC_PARENT);
        if (frame != NULL) func_004cb2f0(frame);
    }
    if (sector) {
        if (!p4rw_view_sector(&gv, atomic)) return 0;
    } else {
        geometry = ptr_at(atomic, P4_ATOMIC_GEOMETRY);
        const void *morph = geometry != NULL ? ptr_at(geometry, P4_GEOM_MORPHTARGET) : NULL;
        if (morph == NULL) return 0;
        p4rw_view_geometry(&gv, geometry, morph);
        skin = p4rw_skin_of(geometry);
        hier = p4rw_hierarchy_of(atomic);
        if (skin == NULL || hier == NULL) {
            skin = hier = NULL;
            world = (const uint8_t *)ptr_at(atomic, P4_ATOMIC_PARENT) + P4_FRAME_LTM;
        }
    }
    const void *camera = p4gl_camera_current();
    if (camera == NULL || gv.numMaterials < 0 || gv.numMaterials > P4_ATOMIC_MAX_MATERIALS) return 0;
    if (skin != NULL && obj3_enabled()) obj3_check(&gv, geometry, skin);
    /* A lock since the last draw means the game may have rewritten the geometry: send it again. The word is cleared once read, as the
     * GL cache does. */
    if (gv.locked != 0) p4pkt_geometry_changed(gv.triangles);
    if (gv.lockedAddr != NULL) *gv.lockedAddr = 0;
    if (!p4pkt_active()) return 1;

    p4rw_gather_lights(sector);
    P4PktLights lights;
    memset(&lights, 0, sizeof lights);
    memcpy(lights.ambient, p4rw_lights.amb, sizeof lights.ambient);
    lights.directionalCount = (uint32_t)p4rw_lights.numDir;
    memcpy(lights.at, p4rw_lights.at, sizeof lights.at);
    memcpy(lights.colour, p4rw_lights.col, sizeof lights.colour);
    p4pkt_lights(&lights);

    float sphere[4] = {0.0f};
    if (!sector && skin == NULL) p4rw_atomic_sphere(atomic, sphere);
    float m[4][4], mvp[16];
    if (!p4gl_camera_object_matrix(sector ? NULL : world, camera, m, mvp)) return 0;
    memset(counts, 0, sizeof(uint32_t) * ((size_t)gv.numMaterials + 1u));
    bucket_counts(&gv, skin == NULL ? (const float *)gv.verts : NULL, mvp, f32_at(camera, P4_CAMERA_NEAR), counts);
    const P4PktGeomSource source = {gv.verts, gv.normals, gv.uv, gv.uv2, gv.prelit, gv.triangles,
                                    skin ? ptr_at(skin, P4_SKIN_MATRICES) : NULL, skin ? ptr_at(skin, P4_SKIN_INDICES) : NULL,
                                    skin ? ptr_at(skin, P4_SKIN_WEIGHTS) : NULL, gv.numVertices, gv.numTriangles, gv.numMaterials, gv.flags,
                                    skin ? i32_at(skin, P4_SKIN_NUMBONES) : 0, sector};
    for (uint32_t b = 0; b <= (uint32_t)gv.numMaterials; b++) {
        if (counts[b] == 0) continue;
        const void *mat = b < (uint32_t)gv.numMaterials ? p4rw_view_material(&gv, b) : NULL;
        const void *texture = mat != NULL ? ptr_at(mat, P4_MATERIAL_TEXTURE) : NULL;
        const void *raster = texture != NULL ? ptr_at(texture, P4_TEXTURE_RASTER) : NULL;
        P4PktState state;

        p4pkt_state_now(&state);
        memcpy(state.sphere, sphere, sizeof state.sphere);
        state.texture = raster != NULL ? P4_H2G(raster) : 0u;
        if (raster != NULL) {
            /* The material's own RwTexture sampler, as the GL backend binds it, not the render states a sprite left behind. */
            const uint32_t sampler = p4gl_texture_sampler(state.texture, (uint32_t)i32_at(texture, P4_TEXTURE_SAMPLER));
            state.filter = sampler & 255u;
            state.addressU = (sampler >> 8) & 15u;
            state.addressV = (sampler >> 12) & 15u;
        }
        if (mat != NULL) memcpy(&state.materialColour, (const uint8_t *)mat + P4_MATERIAL_COLOR, 4);
        p4rw_packet_material(mat);
        p4pkt_draw_mesh(&state, &source, (uint32_t)(uintptr_t)mat, b, counts[b], world,
                        hier ? ptr_at(hier, P4_HANIM_MATRICES) : NULL, hier ? (uint32_t)i32_at(hier, P4_HANIM_NUMNODES) : 0u);
    }
    return 1;
}

#define P4_SMAP_TEXTURES 0x0095C0E0u /* gSmapTexture[9], the minimap's cell tiles (y_misc.c) */
static int smap_tile(uint32_t raster)
{
    for (uint32_t i = 0; i < 9; i++) {
        const uint32_t texture = *(const uint32_t *)P4_G2H(P4_SMAP_TEXTURES + 4u * i);

        if (texture != 0u && *(const uint32_t *)P4_G2H(texture) == raster) return 1; /* RwTexture.raster */
    }
    return 0;
}

/* The Im2D draw as the GL build records it (p4gl_im2d.c im2d_draw). The GL quad batcher records one draw per quad unless the 4:3
 * picture has no HUD scale (p4gl_aspect_width() == 1): the 16:9 captures record each game call, as this does. */
int32_t p4gl_im2d_submit(uint32_t mode, const P4Sky2Vertex *vertices, int32_t numVertices, const uint16_t *indices, int32_t numIndices)
{
    const int line = mode == P4_IM_LINES || mode == P4_IM_LINE_STRIP;
    const int32_t count = indices != NULL ? numIndices : numVertices;
    const int32_t lineCount = line ? (mode == P4_IM_LINES ? count / 2 : count - 1) : 0;

    if (p4gl_gs_skip()) return 1;
    if (line && lineCount <= 0) return 1;
    const uint32_t raster = p4gl_render_state(P4GL_RS_TEXTURERASTER);
    const int zWrite = !line && p4gl_render_state_or(P4GL_RS_ZWRITEENABLE, 1u) != 0u;
    const int ateOff = raster == 0u && zWrite && p4gl_frame_mask_get() == 0u && p4rw_im2d_alpha_all_zero(vertices, numVertices);
    P4Sky2Vertex tile[4];
    if (raster != 0u && numVertices == 4 && p4gl_render_state_or(P4GL_RS_TEXTUREFILTER, 2u) == 1u && smap_tile(raster)) {
        const P4RwRaster *cell = (const P4RwRaster *)P4_G2H(raster);

        memcpy(tile, vertices, sizeof tile);
        smap_uv(tile, 4, (float)cell->width, (float)cell->height);
        vertices = tile;
    }
    p4rw_im2d_record(mode, vertices, numVertices, indices, numIndices, raster, NULL, ateOff, zWrite);
    return 1;
}

/* The Im3D and PTank draw as the GL build records it (p4gl_im3d.c draw_common). Not yet: GL's cut at the near plane (near_cut), which
 * drops a draw with every triangle behind the camera. */
int p4gl_im3d_submit(uint32_t mode, const P4ClipVertex *verts, uint32_t numVerts, int *uploaded, const void *indices, uint32_t indexSize,
                     int32_t count, const P4ClipDrawParams *dp)
{
    (void)uploaded;
    p4rw_im3d_record(mode, verts, numVerts, indices, indexSize, count, dp, dp->raster, NULL);
    return 1;
}

int32_t p4gl_movie_draw(int32_t primitive, uint8_t *vertices, int32_t count)
{
    static int said;
    (void)primitive; (void)vertices; (void)count;
    unrecorded("the movie draw", &said);
    return 1;
}
